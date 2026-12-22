/*
This file is part of NimboGram, an unofficial client based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "data/data_peer_id.h"

namespace Main {
class Session;
} // namespace Main

namespace Nimbo {

// NimboGram Plus, coming soon.

constexpr int kPlusNone = -1;
constexpr int kPlusForever = 0;

// kPlusNone, kPlusForever or a unix time, which may be in the past.
[[nodiscard]] int PlusUntil(UserId userId);
[[nodiscard]] bool HasPlus(UserId userId);

// Updates the status. The callback is called only after a success.
void CheckPlus(
	not_null<Main::Session*> session,
	bool force,
	Fn<void()> done);

} // namespace Nimbo
