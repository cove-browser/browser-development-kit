// Copyright 2026 The BDK Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// favicons.get (services.md 5.14): the icon Chromium's favicon database holds
// for a page URL. It reads the database only; nothing is fetched for the
// caller. A private profile keeps none.

#include <memory>
#include <string>

#include "base/base64.h"
#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/task/cancelable_task_tracker.h"
#include "bdk/engine/services/services.h"
#include "chrome/browser/favicon/favicon_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "components/favicon/core/favicon_service.h"
#include "components/favicon_base/favicon_types.h"
#include "components/keyed_service/core/service_access_type.h"
#include "url/gurl.h"

namespace bdk {

namespace {

base::CancelableTaskTracker& Tracker() {
  static base::NoDestructor<base::CancelableTaskTracker> tracker;
  return *tracker;
}

void Get(const std::shared_ptr<ServiceCall>& c) {
  const GURL url(c->StringOr("url", ""));
  favicon::FaviconService* service =
      c->is_private() ? nullptr
                      : FaviconServiceFactory::GetForProfile(
                            c->profile(), ServiceAccessType::EXPLICIT_ACCESS);
  if (!service || !url.is_valid()) {
    c->Resolve("{\"icon\":null}");
    return;
  }
  // 0 asks for the largest bitmap stored.
  const int size = static_cast<int>(c->Number("size").value_or(0));
  service->GetRawFaviconForPageURL(
      url, {favicon_base::IconType::kFavicon}, size > 0 ? size : 0,
      /*fallback_to_host=*/false,
      base::BindOnce(
          [](std::shared_ptr<ServiceCall> c,
             const favicon_base::FaviconRawBitmapResult& result) {
            if (c->cancelled()) {
              return;
            }
            if (!result.is_valid()) {
              c->Resolve("{\"icon\":null}");
              return;
            }
            c->Resolve(
                "{\"icon\":{\"url\":" + JsonString(result.icon_url.spec()) +
                ",\"data\":" +
                JsonString(base::Base64Encode(*result.bitmap_data)) + "}}");
          },
          c),
      &Tracker());
}

}  // namespace

void AddFaviconsHandlers(HandlerTable& table) {
  table["favicons.get"] = &Get;
}

}  // namespace bdk
