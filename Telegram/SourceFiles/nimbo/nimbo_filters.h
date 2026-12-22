/*
This file is part of NimboGram, an unofficial client based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

class HistoryItem;

namespace Data {
class Session;
} // namespace Data

namespace Nimbo {

// Validates and stores the rules, one per line. Returns the first wrong
// regular expression, or an empty string when everything was saved.
[[nodiscard]] QString SaveFilters(const QString &text);

// Outgoing messages are never filtered.
[[nodiscard]] bool IsFiltered(not_null<const HistoryItem*> item);

// Applies changed rules to the loaded messages and the chats list.
void RefreshFiltered(
	not_null<Data::Session*> owner,
	const std::vector<not_null<const HistoryItem*>> &loaded);

} // namespace Nimbo
