/* [search] (configuration.md 3.9, S1): the first-run search engines of a persistent profile. The
   core reads the resolved table at start and, the first time each persistent profile opens, adds
   the engines through the profile's own search.addEngine, makes the configured one the default
   (search.setDefault) and sets search.suggestions, before the open's result is delivered. Users may
   change all of it afterwards; a marker kept with the profile's application settings makes sure it
   happens once. The commands are the backend's, so the stub and the engine seed alike.
   Platform-neutral C++23. */
#include <utility>

#include "broker_internal.h"
#include "core_internal.h"

namespace bdkcore {
namespace {

constexpr const char* kSeededMarker = "bdk.search.seeded";
constexpr uint32_t kLogWarning = 2;

bdk_status_t resolved_invalid(bdk_error_t* err, const std::string& what) {
    return fail(err, BDK_DOMAIN_CONFIG, BDK_CODE_RESOLVED_INVALID,
                what + " in the resolved configuration");
}

std::string quoted(const std::string& s) {
    return "\"" + json_escape(s) + "\"";
}

/* The steps of one profile's first run, each a host call that starts the next when it ends. */
struct Seed {
    std::shared_ptr<Runtime> rt;
    std::shared_ptr<Profile> profile;
    std::function<void()> done;
    size_t next = 0;        /* the engine added next; engines.size() once all are */
    std::string default_id; /* the id search.addEngine gave the default engine */
    int stage = 0;          /* 0 adding, 1 default, 2 suggestions, 3 finished */
};

void step(const std::shared_ptr<Seed>& seed);

void invoke(const std::shared_ptr<Seed>& seed, const std::string& command,
            const std::string& arguments) {
    bdk_invoke_options_t options{};
    options.struct_size = sizeof options;
    options.profile = seed->profile->handle;
    auto* ctx = new std::shared_ptr<Seed>(seed);
    const bdk_call_t call = broker_invoke_abi(
        seed->rt->handle, &command, 0, view(arguments), &options,
        [](void* c, bdk_error_t error, bdk_string_t json, bdk_buffer_t) {
            auto& s = *static_cast<std::shared_ptr<Seed>*>(c);
            if (error) {
                log_line(s->rt, kLogWarning,
                         "[search]: a first-run step failed: " + str(bdk_error_message(error)));
            } else if (s->stage == 0 && s->next > 0) {
                JsonValue engine;
                const SearchConfig::Engine& added = s->rt->search.engines[s->next - 1];
                if (added.id == s->rt->search.default_id && json_parse(str(json), &engine)) {
                    if (const JsonValue* id = engine.find("id"))
                        s->default_id = id->text;
                }
            }
            post([s] { step(s); });
        },
        nullptr, ctx, [](void* c) { delete static_cast<std::shared_ptr<Seed>*>(c); });
    if (!call) {
        delete ctx;
        post([seed] { step(seed); });
    }
}

void step(const std::shared_ptr<Seed>& seed) {
    const SearchConfig& config = seed->rt->search;
    /* Shut down, or the open was cancelled (its handle is gone): stop, and seed again next time. */
    if (seed->rt->shutting || !seed->profile->open || !seed->profile->handle) {
        seed->done();
        return;
    }
    if (seed->stage == 0 && seed->next < config.engines.size()) {
        const SearchConfig::Engine& e = config.engines[seed->next++];
        std::string args = "{\"name\":" + quoted(e.name) + ",\"keyword\":" + quoted(e.keyword) +
                           ",\"searchUrl\":" + quoted(e.search_url);
        if (!e.suggest_url.empty())
            args += ",\"suggestUrl\":" + quoted(e.suggest_url);
        if (!e.favicon_url.empty())
            args += ",\"faviconUrl\":" + quoted(e.favicon_url);
        invoke(seed, "search.addEngine", args + "}");
        return;
    }
    if (seed->stage == 0) {
        seed->stage = 1;
        if (!seed->default_id.empty()) {
            invoke(seed, "search.setDefault", "{\"id\":" + quoted(seed->default_id) + "}");
            return;
        }
    }
    if (seed->stage == 1) {
        seed->stage = 2;
        invoke(seed, "settings.set",
               std::string("{\"key\":\"search.suggestions\",\"value\":") +
                   (config.suggestions ? "true" : "false") + "}");
        return;
    }
    seed->stage = 3;
    set_profile_marker(*seed->rt, *seed->profile, kSeededMarker);
    seed->done();
}

} // namespace

bdk_status_t search_configure(Runtime& rt, const std::string& resolved, bdk_error_t* err) {
    rt.search = SearchConfig{};
    JsonValue root;
    if (!json_parse(resolved, &root) || root.type != JsonValue::Type::kObject)
        return resolved_invalid(err, "the configuration is not a JSON object; it is invalid");
    const JsonValue* search = root.find("search");
    if (!search)
        return BDK_OK;
    using T = JsonValue::Type;
    const JsonValue* def = search->type == T::kObject ? search->find("default") : nullptr;
    const JsonValue* engines = search->type == T::kObject ? search->find("engines") : nullptr;
    const JsonValue* suggestions =
        search->type == T::kObject ? search->find("suggestions") : nullptr;
    if (!def || def->type != T::kString || !engines || engines->type != T::kObject ||
        (suggestions && suggestions->type != T::kBool))
        return resolved_invalid(err, "\"search\" is not {default, suggestions, engines}");
    SearchConfig config;
    config.present = true;
    config.default_id = def->text;
    config.suggestions = suggestions && suggestions->boolean;
    bool has_default = false;
    for (const JsonMember& m : engines->members) {
        const JsonValue& e = m.second;
        auto text = [&](const char* key) -> const JsonValue* {
            const JsonValue* v = e.type == T::kObject ? e.find(key) : nullptr;
            return v && v->type == T::kString ? v : nullptr;
        };
        const JsonValue* name = text("name");
        const JsonValue* url = text("search_url");
        if (!name || !url)
            return resolved_invalid(err, "the search engine \"" + m.first +
                                             "\" has no name or search_url");
        SearchConfig::Engine engine{m.first, name->text, m.first, url->text, "", ""};
        if (const JsonValue* keyword = text("keyword"))
            engine.keyword = keyword->text;
        if (const JsonValue* suggest = text("suggest_url"))
            engine.suggest_url = suggest->text;
        if (const JsonValue* favicon = text("favicon_url"))
            engine.favicon_url = favicon->text;
        has_default = has_default || m.first == config.default_id;
        config.engines.push_back(std::move(engine));
    }
    if (!has_default)
        return resolved_invalid(err, "\"search.default\" names no engine");
    rt.search = std::move(config);
    return BDK_OK;
}

void search_seed(const std::shared_ptr<Runtime>& rt, const std::shared_ptr<Profile>& profile,
                 std::function<void()> done) {
    if (!rt->search.present || profile->ephemeral || profile_marker(*rt, *profile, kSeededMarker)) {
        done();
        return;
    }
    auto seed = std::make_shared<Seed>();
    seed->rt = rt;
    seed->profile = profile;
    seed->done = std::move(done);
    step(seed);
}

} // namespace bdkcore
