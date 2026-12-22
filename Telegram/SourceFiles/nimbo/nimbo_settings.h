/*
This file is part of NimboGram, an unofficial client based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <rpl/producer.h>
#include <rpl/variable.h>

class QJsonObject;

namespace Nimbo {

// One stored value. Changes are saved at once to tdata/nimbo.json
// and apply to all accounts. Main thread only.
template <typename Type>
class Setting final {
public:
	Setting(const char *key, Type byDefault);
	Setting(const Setting &) = delete;
	Setting &operator=(const Setting &) = delete;

	[[nodiscard]] Type current() const {
		return _value.current();
	}
	[[nodiscard]] rpl::producer<Type> value() const {
		return _value.value();
	}
	[[nodiscard]] rpl::producer<Type> changes() const {
		return _value.changes();
	}
	void set(Type value);

private:
	friend struct Settings;

	void load(const QJsonObject &object);
	void save(QJsonObject &object) const;

	const char *_key = nullptr;
	rpl::variable<Type> _value;

};

struct Settings final {
	Settings();

	// Ghost mode: a part works only while the mode itself is on.
	Setting<bool> ghost = { "ghost", false };
	Setting<bool> ghostRead = { "ghost_read", true };
	Setting<bool> ghostStories = { "ghost_stories", true };
	Setting<bool> ghostOnline = { "ghost_online", true };
	Setting<bool> ghostTyping = { "ghost_typing", true };
	Setting<bool> ghostOffline = { "ghost_offline", true };
	Setting<bool> ghostReadOnAction = { "ghost_read_on_action", false };
	Setting<bool> ghostDelay = { "ghost_delay", false };

	// Spy.
	Setting<bool> keepDeleted = { "keep_deleted", true };
	Setting<bool> keepEdits = { "keep_edits", true };
	Setting<bool> keepMedia = { "keep_media", true };
	Setting<bool> readDates = { "read_dates", true };
	Setting<bool> lastOnline = { "last_online", false };

	// Look. Zero color means the color of the theme.
	Setting<bool> deletedTranslucent = { "deleted_translucent", true };
	Setting<int> deletedColor = { "deleted_color", 0 };

	// The halo over userpics and the sky over the chats list.
	// Zero color means our own colors.
	Setting<bool> halo = { "halo", true };
	Setting<int> haloColor = { "halo_color", 0 };
	Setting<bool> sky = { "sky", true };
	Setting<int> skyColor = { "sky_color", 0 };
	Setting<bool> darkIcon = { "dark_icon", false };

	// The first start puts the Dawn theme, later the choice is respected.
	Setting<bool> themeApplied = { "theme_applied", false };

	Setting<QString> filters = { "filters", QString() };

	// Hide the extras.
	Setting<bool> hidePremium = { "hide_premium", true };
	Setting<bool> hideGifts = { "hide_gifts", true };
	Setting<bool> hideSimilar = { "hide_similar", true };
	Setting<bool> hideStories = { "hide_stories", false };
	Setting<bool> hideSettingsRows = { "hide_settings_rows", false };
	Setting<bool> hideAds = { "hide_ads", false };
	Setting<bool> localPremium = { "local_premium", false };

private:
	template <typename Type>
	friend class Setting;

	template <typename Self, typename Callback>
	static void Enumerate(Self &self, Callback &&callback);

	void saveAll() const;

	bool _loaded = false;

};

[[nodiscard]] Settings &GetSettings();

// Whether this part of the ghost mode is working now.
[[nodiscard]] bool GhostActive(const Setting<bool> &part);

// NimboGram's own phrases are not in Telegram's language packs:
// Russian for the Russian interface, English for all others.
[[nodiscard]] QString Tr(const QString &english, const QString &russian);

} // namespace Nimbo
