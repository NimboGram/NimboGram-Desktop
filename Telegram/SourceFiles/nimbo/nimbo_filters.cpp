/*
This file is part of NimboGram, an unofficial client based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nimbo/nimbo_filters.h"

#include "data/data_folder.h"
#include "data/data_forum.h"
#include "data/data_groups.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "dialogs/dialogs_indexed_list.h"
#include "dialogs/dialogs_main_list.h"
#include "history/history.h"
#include "history/history_item.h"
#include "nimbo/nimbo_settings.h"

#include <QtCore/QRegularExpression>

namespace Nimbo {
namespace {

constexpr auto kMaxCachedResults = 50000;

struct Result {
	// Shares the data with the item, so the same pointer is the same text.
	QString text;
	bool filtered = false;
};

struct Rules {
	QString source;
	std::vector<QRegularExpression> list;
	std::unordered_map<const HistoryItem*, Result> results;
};

[[nodiscard]] QRegularExpression Compile(const QString &line) {
	const auto regex = (line.size() > 2)
		&& line.startsWith('/')
		&& line.endsWith('/');

	// A pattern that backtracks too much gives up instead of freezing the UI.
	return QRegularExpression(
		u"(*LIMIT_MATCH=100000)"_q + (regex
			? line.mid(1, line.size() - 2)
			: QRegularExpression::escape(line)),
		QRegularExpression::CaseInsensitiveOption
			| QRegularExpression::UseUnicodePropertiesOption);
}

[[nodiscard]] Rules &CurrentRules() {
	static auto result = Rules();
	const auto source = GetSettings().filters.current();
	if (result.source != source) {
		result = Rules{ .source = source };
		for (const auto &line : source.split('\n')) {
			const auto trimmed = line.trimmed();
			if (trimmed.isEmpty()) {
				continue;
			}
			auto rule = Compile(trimmed);
			if (rule.isValid()) {
				result.list.push_back(std::move(rule));
			}
		}
	}
	return result;
}

[[nodiscard]] bool MatchesOne(
		Rules &rules,
		not_null<const HistoryItem*> item) {
	if (item->out()
		|| item->isService()
		|| item->isSponsored()
		|| item->isFakeAboutView()
		|| item->history()->peer->isSelf()) {
		return false;
	}
	const auto &text = item->originalText().text;
	if (text.isEmpty()) {
		return false;
	}
	const auto i = rules.results.find(item);
	if (i != end(rules.results)
		&& i->second.text.constData() == text.constData()
		&& i->second.text.size() == text.size()) {
		return i->second.filtered;
	} else if (rules.results.size() >= kMaxCachedResults) {
		rules.results.clear();
	}
	const auto filtered = ranges::any_of(rules.list, [&](
			const QRegularExpression &rule) {
		return rule.match(text).hasMatch();
	});
	rules.results[item] = { text, filtered };
	return filtered;
}

void RefreshPreviews(not_null<Dialogs::MainList*> list) {
	for (const auto &row : *list->indexed()) {
		if (const auto item = row->entry()->chatListMessage()) {
			item->invalidateChatListEntry();
		}
		const auto history = row->history();
		if (const auto forum = history ? history->peer->forum() : nullptr) {
			RefreshPreviews(forum->topicsList());
		}
	}
}

} // namespace

QString SaveFilters(const QString &text) {
	for (const auto &line : text.split('\n')) {
		const auto trimmed = line.trimmed();
		if (!trimmed.isEmpty() && !Compile(trimmed).isValid()) {
			return trimmed;
		}
	}
	GetSettings().filters.set(text.trimmed());
	return QString();
}

bool IsFiltered(not_null<const HistoryItem*> item) {
	auto &rules = CurrentRules();
	if (rules.list.empty()) {
		return false;
	}

	// An album is hidden as a whole, its caption may be in any part.
	if (const auto group = item->history()->owner().groups().find(item)) {
		return ranges::any_of(group->items, [&](
				not_null<const HistoryItem*> part) {
			return MatchesOne(rules, part);
		});
	}
	return MatchesOne(rules, item);
}

void RefreshFiltered(
		not_null<Data::Session*> owner,
		const std::vector<not_null<const HistoryItem*>> &loaded) {
	for (const auto &item : loaded) {
		owner->requestItemViewRefresh(item);
	}
	RefreshPreviews(owner->chatsList());
	if (const auto archive = owner->folderLoaded(Data::Folder::kId)) {
		RefreshPreviews(owner->chatsList(archive));
	}
	owner->sendHistoryChangeNotifications();
}

} // namespace Nimbo
