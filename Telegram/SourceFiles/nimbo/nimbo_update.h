/*
This file is part of NimboGram, an unofficial client based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

namespace Main {
class Session;
} // namespace Main

namespace Window {
class SessionController;
} // namespace Window

namespace Nimbo {

// Last posts of a public channel, straight from the server: nothing is added
// to the chat history, the channel is not joined and not marked as read.
void RequestPosts(
	not_null<Main::Session*> session,
	const QString &username,
	int limit,
	Fn<void(const QVector<MTPMessage> &posts)> done,
	Fn<void()> fail);

// Checks the NimboGram channels now and then every few hours.
void CheckChannels(Main::Session *session);

// Text of the update button: a click downloads the new version, the next one
// puts it in place of this one and restarts. Empty when there is no update.
[[nodiscard]] rpl::producer<QString> UpdateButtonText();
void UpdateButtonClicked(not_null<Window::SessionController*> controller);

} // namespace Nimbo
