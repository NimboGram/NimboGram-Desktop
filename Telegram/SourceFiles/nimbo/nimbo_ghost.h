/*
This file is part of NimboGram, an unofficial client based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

class History;
class HistoryItem;

namespace Api {
struct MessageToSend;
struct SendAction;
struct SendOptions;
} // namespace Api

namespace Main {
class Session;
} // namespace Main

namespace Window {
class SessionController;
} // namespace Window

namespace Nimbo {

void ToggleGhost(not_null<Window::SessionController*> controller);

// Nobody sees who has read a broadcast channel, so those are reported.
[[nodiscard]] bool HideRead(not_null<const History*> history);

// Call before the item is marked: opened self-destructing media expires.
[[nodiscard]] bool HideContentsRead(not_null<const HistoryItem*> item);

// Desktop has no message database, so chats read without telling the server
// would be unread again after a restart. We remember them ourselves.
void KeepHiddenRead(
	not_null<const History*> history,
	MsgId topicRootId,
	PeerId sublistPeerId,
	MsgId tillId);
void RestoreHiddenRead(
	not_null<History*> history,
	MsgId serverTillId,
	MsgId topMessageId);

// For topics and sublists. Zero if there is something new to read.
[[nodiscard]] MsgId HiddenReadTill(
	not_null<const History*> history,
	MsgId topicRootId,
	PeerId sublistPeerId,
	MsgId serverTillId,
	MsgId topMessageId);

// A message or a reaction we send reads the chat it goes to.
void ReadOnAction(
	not_null<History*> history,
	MsgId topicRootId,
	PeerId sublistPeerId);

// The server shows us online after some requests.
void GoOffline(not_null<Main::Session*> session);

// Sending with a delay: a scheduled message never shows us online.
[[nodiscard]] bool DelaysSending(not_null<const History*> history);

// Must be called before the local message is created. Does ReadOnAction too.
void BeforeSending(Api::SendAction &action, const QString &text = QString());

// Does nothing without a text: this is how chats are marked as read and
// how forwards go without a comment.
void BeforeSending(Api::MessageToSend &message);

// An upload could take longer than the delay.
void RefreshDelay(Api::SendOptions &options);

} // namespace Nimbo
