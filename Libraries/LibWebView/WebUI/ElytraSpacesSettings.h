/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/JsonValue.h>
#include <AK/StringView.h>

namespace WebView::ElytraSpacesSettings {

using Interface = Function<void(JsonValue)>;
using RegisterInterface = Function<void(StringView, Interface)>;
using SendMessage = Function<void(StringView, JsonValue)>;

// The settings page's Spaces section, for the Elytra layout: it lists the sidebar store's spaces, and creates, edits,
// reorders and deletes them.
void register_interfaces(RegisterInterface const&, SendMessage);

}
