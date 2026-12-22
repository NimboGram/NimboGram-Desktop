/*
This file is part of NimboGram, an unofficial client based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nimbo/nimbo_details.h"

#include "base/timer.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_changes.h"
#include "data/data_document.h"
#include "data/data_lastseen_status.h"
#include "data/data_media_types.h"
#include "data/data_photo.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_components.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "nimbo/nimbo_kept.h"
#include "nimbo/nimbo_plus.h"
#include "nimbo/nimbo_settings.h"
#include "settings.h"
#include "settings/settings_common.h"
#include "ui/layers/generic_box.h"
#include "ui/layers/show.h"
#include "ui/text/format_values.h"
#include "ui/text/text_utilities.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/popup_menu.h"
#include "ui/wrap/vertical_layout.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"

#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QLocale>
#include <QtCore/QSaveFile>

namespace Nimbo {
namespace {

constexpr auto kSaveOnlineDelay = 5 * crl::time(1000);

using DetailsRows = std::vector<std::pair<QString, QString>>;

[[nodiscard]] QString TimeText(const QTime &time) {
	const auto locale = QLocale();
	auto format = locale.timeFormat(QLocale::ShortFormat);
	const auto minutes = format.indexOf(u"mm"_q);
	if (minutes > 0 && !format.contains('s')) {
		format.insert(minutes + 2, format[minutes - 1] + u"ss"_q);
	}
	return locale.toString(time, format);
}

[[nodiscard]] QString DateTimeText(TimeId when) {
	const auto parsed = base::unixtime::parse(when);
	return QLocale().toString(parsed.date(), QLocale::ShortFormat)
		+ ' '
		+ TimeText(parsed.time());
}

[[nodiscard]] DetailsRows CollectDetails(not_null<HistoryItem*> item) {
	auto result = DetailsRows();
	const auto add = [&](QString label, QString value) {
		result.emplace_back(std::move(label), std::move(value));
	};
	const auto peer = item->history()->peer;
	add(
		Tr(u"Message ID"_q, u"ID сообщения"_q),
		QString::number(item->id.bare));
	add(Tr(u"Chat ID"_q, u"ID чата"_q), PeerIdText(peer));
	if (!item->isPost() || item->from() != peer) {
		add(
			Tr(u"Sender ID"_q, u"ID отправителя"_q),
			PeerIdText(item->from()));
	}
	add(Tr(u"Sent"_q, u"Отправлено"_q), DateTimeText(item->date()));
	if (const auto edited = item->Get<HistoryMessageEdited>()
		; edited && edited->date) {
		add(Tr(u"Edited"_q, u"Изменено"_q), DateTimeText(edited->date));
	}
	if (const auto read = item->out() ? KeptReadDate(item) : TimeId()) {
		add(Tr(u"Read"_q, u"Прочитано"_q), DateTimeText(read));
	}
	if (const auto forwarded = item->Get<HistoryMessageForwarded>()) {
		if (forwarded->originalDate) {
			add(
				Tr(u"Original sent"_q, u"Оригинал отправлен"_q),
				DateTimeText(forwarded->originalDate));
		}
		if (const auto sender = forwarded->originalSender) {
			add(
				Tr(u"Original sender ID"_q, u"ID автора оригинала"_q),
				PeerIdText(sender));
		}
	}
	if (const auto views = item->viewsCount(); views > 0) {
		add(Tr(u"Views"_q, u"Просмотры"_q), QString::number(views));
	}
	const auto media = item->media();
	const auto document = media ? media->document() : nullptr;
	const auto photo = media ? media->photo() : nullptr;
	if (document) {
		if (const auto name = document->filename(); !name.isEmpty()) {
			add(Tr(u"File"_q, u"Файл"_q), name);
		}
		if (const auto type = document->mimeString(); !type.isEmpty()) {
			add(Tr(u"Type"_q, u"Тип"_q), type);
		}
	}
	const auto size = document
		? document->size
		: photo
		? int64(photo->imageByteSize(Data::PhotoSize::Large))
		: int64();
	if (size > 0) {
		add(Tr(u"Size"_q, u"Размер"_q), Ui::FormatSizeText(size));
	}
	return result;
}

void DetailsBox(
		not_null<Ui::GenericBox*> box,
		std::shared_ptr<Ui::Show> show,
		const DetailsRows &rows) {
	box->setTitle(rpl::single(Tr(u"Details"_q, u"Подробности"_q)));
	box->setWidth(st::boxWideWidth);
	for (const auto &[label, value] : rows) {
		::Settings::AddButtonWithLabel(
			box->verticalLayout(),
			rpl::single(label),
			rpl::single(value),
			st::settingsButtonNoIcon
		)->setClickedCallback([=, value = value] {
			CopyWithToast(value, show);
		});
	}
	box->addButton(tr::lng_close(), [=] { box->closeBox(); });
}

// The moments when people were noticed online, for all accounts.
class OnlineLog final {
public:
	OnlineLog();

	void notice(UserId userId, TimeId when);
	[[nodiscard]] TimeId lookup(UserId userId) const;

private:
	void save() const;
	void refreshUsers() const;

	base::flat_map<UserId, TimeId> _times;
	base::Timer _saveTimer;
	rpl::lifetime _lifetime;

};

[[nodiscard]] QString OnlineLogPath() {
	return cWorkingDir() + u"tdata/nimbo_last_online.json"_q;
}

OnlineLog::OnlineLog() : _saveTimer([=] { save(); }) {
	auto file = QFile(OnlineLogPath());
	if (file.open(QIODevice::ReadOnly)) {
		const auto object = QJsonDocument::fromJson(file.readAll()).object();
		for (auto i = object.begin(); i != object.end(); ++i) {
			const auto userId = UserId(i.key().toULongLong());
			const auto when = TimeId(i.value().toInt());
			if (userId && when > 0) {
				_times.emplace(userId, when);
			}
		}
	}
	GetSettings().lastOnline.changes() | rpl::on_next([=] {
		refreshUsers();
	}, _lifetime);
}

void OnlineLog::notice(UserId userId, TimeId when) {
	_times[userId] = when;
	if (!_saveTimer.isActive()) {
		_saveTimer.callOnce(kSaveOnlineDelay);
	}
}

TimeId OnlineLog::lookup(UserId userId) const {
	const auto i = _times.find(userId);
	return (i != end(_times)) ? i->second : 0;
}

void OnlineLog::save() const {
	auto object = QJsonObject();
	for (const auto &[userId, when] : _times) {
		object.insert(QString::number(userId.bare), when);
	}
	auto file = QSaveFile(OnlineLogPath());
	if (!file.open(QIODevice::WriteOnly)
		|| file.write(
			QJsonDocument(object).toJson(QJsonDocument::Compact)) < 0
		|| !file.commit()) {
		LOG(("Nimbo Error: could not save last online."));
	}
}

void OnlineLog::refreshUsers() const {
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		const auto session = account->maybeSession();
		if (!session) {
			continue;
		}
		for (const auto &[userId, when] : _times) {
			if (const auto user = session->data().userLoaded(userId)) {
				session->changes().peerUpdated(
					user,
					Data::PeerUpdate::Flag::OnlineStatus);
			}
		}
	}
}

[[nodiscard]] OnlineLog &Log() {
	// Never destroyed: widgets may read it while the app is closing.
	static const auto result = new OnlineLog();
	return *result;
}

} // namespace

void AddDetailsAction(
		not_null<Ui::PopupMenu*> menu,
		std::shared_ptr<Ui::Show> show,
		HistoryItem *item) {
	if (!item || !item->isRegular() || item->isSponsored()) {
		return;
	}
	const auto owner = &item->history()->owner();
	const auto itemId = item->fullId();
	menu->addAction(Tr(u"Details"_q, u"Подробности"_q), [=] {
		if (const auto item = owner->message(itemId)) {
			show->show(Box(DetailsBox, show, CollectDetails(item)));
		}
	}, &st::menuIconInfo);
}

QString PeerIdText(not_null<const PeerData*> peer) {
	if (peer->isUser()) {
		return QString::number(peerToUser(peer->id).bare);
	} else if (peer->isChat()) {
		return QString::number(-int64(peerToChat(peer->id).bare));
	}
	return QString::number(
		-1000000000000LL - int64(peerToChannel(peer->id).bare));
}

rpl::producer<QString> PeerIdLabelValue(not_null<PeerData*> peer) {
	return peer->session().changes().peerFlagsValue(
		peer,
		Data::PeerUpdate::Flag::Photo
	) | rpl::map([=] {
		static const auto kPlaces = std::array{
			u"Miami, US"_q,
			u"Amsterdam, NL"_q,
			u"Miami, US"_q,
			u"Amsterdam, NL"_q,
			u"Singapore, SG"_q,
		};
		auto result = u"ID"_q;
		const auto location = peer->userpicLocation();
		const auto file = std::get_if<StorageFileLocation>(
			&location.file().data);
		const auto dc = file ? int(file->dcId()) : 0;
		if (dc >= 1 && dc <= int(kPlaces.size())) {
			result += u" · DC%1, %2"_q.arg(dc).arg(kPlaces[dc - 1]);
		}
		if (peer->isUser() && HasPlus(peerToUser(peer->id))) {
			result += u" · NimboGram Plus"_q;
		}
		return result;
	});
}

void CopyWithToast(const QString &text, std::shared_ptr<Ui::Show> show) {
	TextUtilities::SetClipboardText(TextForMimeData::Simple(text));
	show->showToast(tr::lng_text_copied(tr::now));
}

QString ExactLastSeen(TimeId when, TimeId now) {
	const auto parsed = base::unixtime::parse(when);
	const auto today = base::unixtime::parse(now).date();
	const auto time = TimeText(parsed.time());
	if (parsed.date() == today) {
		return tr::lng_status_lastseen_today(tr::now, lt_time, time);
	} else if (parsed.date().addDays(1) == today) {
		return tr::lng_status_lastseen_yesterday(tr::now, lt_time, time);
	}
	return tr::lng_status_lastseen_date_time(
		tr::now,
		lt_date,
		QLocale().toString(parsed.date(), QLocale::ShortFormat),
		lt_time,
		time);
}

void NoticeOnline(not_null<UserData*> user) {
	if (GetSettings().lastOnline.current() && !user->isSelf()) {
		Log().notice(peerToUser(user->id), base::unixtime::now());
	}
}

QString NoticedLastSeen(not_null<UserData*> user, TimeId now) {
	const auto status = user->lastseen();
	if (!status.isHidden() || status.isLongAgo() || status.isOnline(now)) {
		return QString();
	}
	const auto when = Log().lookup(peerToUser(user->id));
	return (when && GetSettings().lastOnline.current())
		? (u"~ "_q + ExactLastSeen(when, now))
		: QString();
}

} // namespace Nimbo
