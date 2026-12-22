/*
This file is part of NimboGram, an unofficial client based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nimbo/nimbo_settings.h"

#include "lang/lang_keys.h"
#include "settings.h"

#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>

namespace Nimbo {
namespace {

[[nodiscard]] QString SettingsPath() {
	return cWorkingDir() + u"tdata/nimbo.json"_q;
}

} // namespace

template <typename Type>
Setting<Type>::Setting(const char *key, Type byDefault)
: _key(key)
, _value(std::move(byDefault)) {
}

template <typename Type>
void Setting<Type>::set(Type value) {
	if (_value.current() == value) {
		return;
	}
	_value = std::move(value);
	GetSettings().saveAll();
}

template <typename Type>
void Setting<Type>::load(const QJsonObject &object) {
	const auto value = object.value(QLatin1String(_key));
	if constexpr (std::is_same_v<Type, bool>) {
		if (value.isBool()) {
			_value = value.toBool();
		}
	} else if constexpr (std::is_same_v<Type, int>) {
		if (value.isDouble()) {
			_value = value.toInt();
		}
	} else {
		if (value.isString()) {
			_value = value.toString();
		}
	}
}

template <typename Type>
void Setting<Type>::save(QJsonObject &object) const {
	object.insert(QLatin1String(_key), _value.current());
}

template class Setting<bool>;
template class Setting<int>;
template class Setting<QString>;

template <typename Self, typename Callback>
void Settings::Enumerate(Self &self, Callback &&callback) {
	callback(self.ghost);
	callback(self.ghostRead);
	callback(self.ghostStories);
	callback(self.ghostOnline);
	callback(self.ghostTyping);
	callback(self.ghostOffline);
	callback(self.ghostReadOnAction);
	callback(self.ghostDelay);
	callback(self.keepDeleted);
	callback(self.keepEdits);
	callback(self.keepMedia);
	callback(self.readDates);
	callback(self.lastOnline);
	callback(self.deletedTranslucent);
	callback(self.deletedColor);
	callback(self.halo);
	callback(self.haloColor);
	callback(self.sky);
	callback(self.skyColor);
	callback(self.darkIcon);
	callback(self.themeApplied);
	callback(self.filters);
	callback(self.hidePremium);
	callback(self.hideGifts);
	callback(self.hideSimilar);
	callback(self.hideStories);
	callback(self.hideSettingsRows);
	callback(self.hideAds);
	callback(self.localPremium);
}

Settings::Settings() {
	auto file = QFile(SettingsPath());
	if (file.open(QIODevice::ReadOnly)) {
		const auto object = QJsonDocument::fromJson(file.readAll()).object();
		Enumerate(*this, [&](auto &setting) { setting.load(object); });
	}
	_loaded = true;
}

void Settings::saveAll() const {
	Expects(_loaded);

	auto object = QJsonObject();
	Enumerate(*this, [&](const auto &setting) { setting.save(object); });
	auto file = QSaveFile(SettingsPath());
	if (!file.open(QIODevice::WriteOnly)
		|| file.write(QJsonDocument(object).toJson()) < 0
		|| !file.commit()) {
		LOG(("Nimbo Error: could not save settings."));
	}
}

Settings &GetSettings() {
	// Never destroyed: widgets may read it while the app is closing.
	static const auto result = new Settings();
	return *result;
}

bool GhostActive(const Setting<bool> &part) {
	return GetSettings().ghost.current() && part.current();
}

QString Tr(const QString &english, const QString &russian) {
	return Lang::LanguageIdOrDefault(Lang::Id()).startsWith(u"ru"_q)
		? russian
		: english;
}

} // namespace Nimbo
