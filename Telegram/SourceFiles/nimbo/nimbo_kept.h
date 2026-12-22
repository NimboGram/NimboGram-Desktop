/*
This file is part of NimboGram, an unofficial client based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

class History;
class HistoryItem;

namespace Main {
class Session;
} // namespace Main

namespace Ui {
class PopupMenu;
class Show;
} // namespace Ui

namespace Nimbo {

// The local archive of deleted messages, earlier texts and read dates.
// One file per account under tdata, never sent anywhere.

// All accounts. Also removes the copied attachments.
void ClearKept();

// This account only. Import merges and never erases.
[[nodiscard]] bool ExportKept(
	not_null<Main::Session*> session,
	const QString &path);
[[nodiscard]] bool ImportKept(
	not_null<Main::Session*> session,
	const QString &path);

[[nodiscard]] QString KeptMediaFolder();
[[nodiscard]] int64 KeptMediaSize();

// Zero when unknown.
[[nodiscard]] TimeId KeptReadDate(not_null<const HistoryItem*> item);

[[nodiscard]] bool IsKeptDeleted(not_null<const HistoryItem*> item);

// Same, but for an album it is enough that one of its parts is kept.
[[nodiscard]] bool IsKeptDeletedView(not_null<const HistoryItem*> item);

// Hooks for Telegram's own code.

// Remembers how the message came from the server, in memory only.
void RememberMessage(not_null<HistoryItem*> item, const MTPMessage &data);

// Must be called before the edition is applied.
void RememberEdit(not_null<HistoryItem*> item, const MTPMessage &data);

void RememberRead(
	not_null<Main::Session*> session,
	PeerId peerId,
	MsgId outboxTillId);

// Someone deleted the message. True if it must stay in the chat.
[[nodiscard]] bool KeepDeleted(not_null<HistoryItem*> item);

// The message or a part of the chat is removed for good.
void ForgetKept(not_null<HistoryItem*> item);
void ForgetKeptTill(not_null<History*> history, MsgId tillId);

// Kept messages of the loaded part of the chat that have no view, oldest
// first. shortcut: the main chat only, topics lose them after a restart.
[[nodiscard]] std::vector<not_null<HistoryItem*>> KeptWithoutView(
	not_null<History*> history);

void AddEditsAction(
	not_null<Ui::PopupMenu*> menu,
	HistoryItem *item,
	std::shared_ptr<Ui::Show> show);

// Checks the storage format on a temporary file, for the command line flag
// -nimbo-kept-check. Returns zero or the number of the failed check.
[[nodiscard]] int KeptSelfCheck();

} // namespace Nimbo
