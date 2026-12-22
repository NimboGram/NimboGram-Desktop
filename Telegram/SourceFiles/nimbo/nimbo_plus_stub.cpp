/*
This file is part of NimboGram, an unofficial client based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nimbo/nimbo_plus.h"

// NimboGram Plus is coming soon. This placeholder is used when its private
// part is not available.

namespace Nimbo {

int PlusUntil(UserId userId) {
	return kPlusNone;
}

bool HasPlus(UserId userId) {
	return false;
}

void CheckPlus(
		not_null<Main::Session*> session,
		bool force,
		Fn<void()> done) {
	if (done) {
		done();
	}
}

} // namespace Nimbo
