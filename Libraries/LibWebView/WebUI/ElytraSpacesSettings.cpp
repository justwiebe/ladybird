/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/RefCounted.h>
#include <LibWebView/SidebarStore.h>
#include <LibWebView/WebUI/ElytraSpacesSettings.h>

namespace WebView::ElytraSpacesSettings {

static constexpr StringView color_to_string(ColorTheme color)
{
    switch (color) {
#define __ENUMERATE_COLOR_THEME(name, string) \
    case ColorTheme::name:                    \
        return string##sv;
        ENUMERATE_COLOR_THEMES(__ENUMERATE_COLOR_THEME)
#undef __ENUMERATE_COLOR_THEME
    }
    VERIFY_NOT_REACHED();
}

static Optional<ColorTheme> color_from_string(StringView color)
{
#define __ENUMERATE_COLOR_THEME(name, string) \
    if (color == string##sv)                  \
        return ColorTheme::name;
    ENUMERATE_COLOR_THEMES(__ENUMERATE_COLOR_THEME)
#undef __ENUMERATE_COLOR_THEME
    return {};
}

static String string_of(JsonObject const& object, StringView key)
{
    auto value = object.get_string(key);
    return value.has_value() ? *value : String {};
}

static JsonObject serialize_spaces()
{
    JsonObject result;
    JsonArray spaces;
    if (auto* store = SidebarStore::the()) {
        for (auto const& space : store->spaces()) {
            JsonObject object;
            object.set("id"sv, space.id);
            object.set("name"sv, space.name);
            object.set("icon"sv, space.icon);
            object.set("displayIcon"sv, space.display_icon());
            object.set("color"sv, color_to_string(space.color));
            spaces.must_append(move(object));
        }
    }
    result.set("available"sv, SidebarStore::the() != nullptr);
    result.set("spaces"sv, move(spaces));
    return result;
}

static Optional<SidebarSpaceId> space_id_of(JsonValue const& data)
{
    if (!data.is_object())
        return {};
    auto id = data.as_object().get_integer<i64>("id"sv);
    if (!id.has_value() || !SidebarStore::the() || !SidebarStore::the()->has_space(*id))
        return {};
    return *id;
}

static void notify_windows()
{
    if (auto* store = SidebarStore::the(); store && store->on_spaces_changed_elsewhere)
        store->on_spaces_changed_elsewhere();
}

void register_interfaces(RegisterInterface const& register_interface, SendMessage send_message)
{
    struct Sender : RefCounted<Sender> {
        explicit Sender(SendMessage send_message)
            : send_message(move(send_message))
        {
        }
        void operator()() const { send_message("elytraSpaces"sv, serialize_spaces()); }
        SendMessage send_message;
    };
    auto shared_send = make_ref_counted<Sender>(move(send_message));

    register_interface("elytraLoadSpaces"sv, [shared_send](JsonValue const&) {
        (*shared_send)();
    });

    register_interface("elytraCreateSpace"sv, [shared_send](JsonValue const& data) {
        auto* store = SidebarStore::the();
        if (!store || !data.is_object())
            return;
        auto const& object = data.as_object();
        auto name = string_of(object, "name"sv);
        if (name.is_empty())
            name = "New Space"_string;
        auto icon = string_of(object, "icon"sv);
        auto color = color_from_string(string_of(object, "color"sv)).value_or(ColorTheme::Neutral);
        (void)store->add_space(move(name), move(icon), color);
        notify_windows();
        (*shared_send)();
    });

    register_interface("elytraUpdateSpace"sv, [shared_send](JsonValue const& data) {
        auto id = space_id_of(data);
        if (!id.has_value())
            return;
        auto& store = *SidebarStore::the();
        auto const& object = data.as_object();
        if (auto name = object.get_string("name"sv); name.has_value() && !name->is_empty())
            store.set_space_name(*id, *name);
        if (auto icon = object.get_string("icon"sv); icon.has_value())
            store.set_space_icon(*id, *icon);
        if (auto color = color_from_string(string_of(object, "color"sv)); color.has_value())
            store.set_space_color(*id, *color);
        notify_windows();
        (*shared_send)();
    });

    register_interface("elytraMoveSpace"sv, [shared_send](JsonValue const& data) {
        auto id = space_id_of(data);
        auto index = data.is_object() ? data.as_object().get_integer<i64>("index"sv) : Optional<i64> {};
        if (!id.has_value() || !index.has_value() || *index < 0)
            return;
        (void)SidebarStore::the()->move_space(*id, static_cast<size_t>(*index));
        notify_windows();
        (*shared_send)();
    });

    // NB: The page asks for confirmation first. The windows close the tabs of the space as they hear of it.
    register_interface("elytraDeleteSpace"sv, [shared_send](JsonValue const& data) {
        auto id = space_id_of(data);
        if (!id.has_value())
            return;
        (void)SidebarStore::the()->remove_space(*id);
        notify_windows();
        (*shared_send)();
    });
}

}
