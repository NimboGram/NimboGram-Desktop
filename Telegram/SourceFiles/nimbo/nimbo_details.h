/*
This file is part of NimboGram, an unofficial client based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

class HistoryItem;
class PeerData;
class UserData;

namespace Ui {
class PopupMenu;
class Show;
} // namespace Ui

namespace Nimbo {

// "Details" in the context menu of a message.
void AddDetailsAction(
	not_null<Ui::PopupMenu*> menu,
	std::shared_ptr<Ui::Show> show,
	HistoryItem *item);

// The id in the form bots and other apps use:
// channels and supergroups start with -100, basic groups with a minus.
[[nodiscard]] QString PeerIdText(not_null<const PeerData*> peer);

// The line under the id in a profile: data center and NimboGram Plus.
[[nodiscard]] rpl::producer<QString> PeerIdLabelValue(
	not_null<PeerData*> peer);

void CopyWithToast(const QString &text, std::shared_ptr<Ui::Show> show);

// "last seen today at 12:34:56".
[[nodiscard]] QString ExactLastSeen(TimeId when, TimeId now);

// Remembers the moment when the server says that somebody is online.
void NoticeOnline(not_null<UserData*> user);

// "~ last seen ..." for the one who hides it, empty when unknown.
[[nodiscard]] QString NoticedLastSeen(not_null<UserData*> user, TimeId now);

} // namespace Nimbo
