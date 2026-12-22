/*
This file is part of NimboGram, an unofficial client based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nimbo/nimbo_ghost.h"

#include "api/api_common.h"
#include "api/api_updates.h"
#include "apiwrap.h"
#include "base/call_delayed.h"
#include "base/unixtime.h"
#include "data/components/ephemeral_messages.h"
#include "data/data_channel.h"
#include "data/data_forum_topic.h"
#include "data/data_media_types.h"
#include "data/data_peer.h"
#include "data/data_saved_sublist.h"
#include "data/data_session.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_session.h"
#include "nimbo/nimbo_settings.h"
#include "settings.h"
#include "window/window_session_controller.h"

#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>

namespace Nimbo {
namespace {

constexpr auto kSendDelay = TimeId(12);
constexpr auto kOfflineDelay = crl::time(1500);
constexpr auto kCountLimit = 100;

// Account -> chat -> the last message read here, but not on the server.
using HiddenReads = base::flat_map<QString, base::flat_map<QString, int64>>;

[[nodiscard]] QString ReadsPath() {
	return cWorkingDir() + u"tdata/nimbo_ghost.json"_q;
}

[[nodiscard]] HiddenReads LoadReads() {
	auto result = HiddenReads();
	auto file = QFile(ReadsPath());
	if (!file.open(QIODevice::ReadOnly)) {
		return result;
	}
	const auto root = QJsonDocument::fromJson(file.readAll()).object();
	for (auto i = root.begin(); i != root.end(); ++i) {
		const auto chats = i.value().toObject();
		for (auto j = chats.begin(); j != chats.end(); ++j) {
			const auto till = int64(j.value().toDouble());
			if (IsServerMsgId(MsgId(till))) {
				result[i.key()][j.key()] = till;
			}
		}
	}
	return result;
}

[[nodiscard]] HiddenReads &Reads() {
	static auto result = LoadReads();
	return result;
}

void SaveReads() {
	// Reading a whole folder changes many chats at once, write it once.
	static auto scheduled = false;
	if (std::exchange(scheduled, true)) {
		return;
	}
	crl::on_main([] {
		scheduled = false;
		auto root = QJsonObject();
		for (const auto &[account, chats] : Reads()) {
			auto object = QJsonObject();
			for (const auto &[chat, till] : chats) {
				object.insert(chat, double(till));
			}
			root.insert(account, object);
		}
		auto file = QSaveFile(ReadsPath());
		if (!file.open(QIODevice::WriteOnly)
			|| file.write(QJsonDocument(root).toJson()) < 0
			|| !file.commit()) {
			LOG(("Nimbo Error: could not save hidden reads."));
		}
	});
}

[[nodiscard]] QString AccountKey(not_null<const History*> history) {
	return QString::number(history->session().uniqueId());
}

[[nodiscard]] QString ChatKey(
		not_null<const History*> history,
		MsgId topicRootId,
		PeerId sublistPeerId) {
	return u"%1_%2_%3"_q
		.arg(history->peer->id.value)
		.arg(topicRootId.bare)
		.arg(sublistPeerId.value);
}

void ForgetHiddenRead(
		not_null<const History*> history,
		const QString &chat) {
	auto &reads = Reads();
	const auto i = reads.find(AccountKey(history));
	if (i != end(reads) && i->second.remove(chat)) {
		SaveReads();
	}
}

[[nodiscard]] MsgId LookupHiddenRead(
		not_null<const History*> history,
		MsgId topicRootId,
		PeerId sublistPeerId,
		MsgId serverTillId) {
	const auto &reads = Reads();
	const auto i = reads.find(AccountKey(history));
	if (i == end(reads)) {
		return MsgId();
	}
	const auto chat = ChatKey(history, topicRootId, sublistPeerId);
	const auto j = i->second.find(chat);
	if (j == end(i->second)) {
		return MsgId();
	}
	const auto till = MsgId(j->second);
	if (serverTillId >= till) {
		ForgetHiddenRead(history, chat);
		return MsgId();
	}
	return till;
}

} // namespace

void ToggleGhost(not_null<Window::SessionController*> controller) {
	auto &ghost = GetSettings().ghost;
	const auto now = !ghost.current();
	ghost.set(now);
	controller->showToast(now
		? Tr(u"Ghost mode is on"_q, u"Режим призрака включён"_q)
		: Tr(u"Ghost mode is off"_q, u"Режим призрака выключен"_q));
}

bool HideRead(not_null<const History*> history) {
	return GhostActive(GetSettings().ghostRead)
		&& !history->peer->isBroadcast();
}

bool HideContentsRead(not_null<const HistoryItem*> item) {
	const auto media = item->media();
	return GhostActive(GetSettings().ghostRead)
		&& item->isIncomingUnreadMedia()
		&& (!media || !media->ttlSeconds());
}

void KeepHiddenRead(
		not_null<const History*> history,
		MsgId topicRootId,
		PeerId sublistPeerId,
		MsgId tillId) {
	auto &till = Reads()[AccountKey(history)][ChatKey(
		history,
		topicRootId,
		sublistPeerId)];
	if (till < tillId.bare) {
		till = tillId.bare;
		SaveReads();
	}
}

void RestoreHiddenRead(
		not_null<History*> history,
		MsgId serverTillId,
		MsgId topMessageId) {
	const auto till = LookupHiddenRead(
		history,
		MsgId(),
		PeerId(),
		serverTillId);
	if (!till || history->inboxReadTillId() > till) {
		return;
	} else if (till >= topMessageId) {
		history->setInboxReadTill(till);
		history->setUnreadCount(0);
		return;
	}
	// The server counts from its own position, so count the rest here.
	history->session().api().request(MTPmessages_GetHistory(
		history->peer->input(),
		MTP_int(0), // offset_id
		MTP_int(0), // offset_date
		MTP_int(0), // add_offset
		MTP_int(kCountLimit),
		MTP_int(0), // max_id
		MTP_int(till), // min_id
		MTP_long(0) // hash
	)).done([=](const MTPmessages_Messages &result) {
		const auto count = result.match([](
				const MTPDmessages_messagesNotModified &) {
			return kCountLimit;
		}, [&](const auto &data) {
			const auto &list = data.vmessages().v;
			// shortcut: with over 100 new messages the server's
			// count is left, page through them if it matters.
			return (list.size() >= kCountLimit)
				? kCountLimit
				: int(ranges::count_if(list, [&](const MTPMessage &message) {
					return message.match([](const MTPDmessageEmpty &) {
						return false;
					}, [&](const auto &data) {
						return !data.is_out() && (data.vid().v > till.bare);
					});
				}));
		});
		if (count < kCountLimit && history->inboxReadTillId() <= till) {
			history->setInboxReadTill(till);
			history->setUnreadCount(count);
			history->updateChatListEntry();
		}
	}).send();
}

MsgId HiddenReadTill(
		not_null<const History*> history,
		MsgId topicRootId,
		PeerId sublistPeerId,
		MsgId serverTillId,
		MsgId topMessageId) {
	const auto till = LookupHiddenRead(
		history,
		topicRootId,
		sublistPeerId,
		serverTillId);
	return (till >= topMessageId) ? till : MsgId();
}

void ReadOnAction(
		not_null<History*> history,
		MsgId topicRootId,
		PeerId sublistPeerId) {
	if (!HideRead(history)
		|| !GetSettings().ghostReadOnAction.current()) {
		return;
	}
	const auto peer = history->peer;
	const auto topic = topicRootId
		? peer->forumTopicFor(topicRootId)
		: nullptr;
	const auto sublist = (!topic && sublistPeerId)
		? peer->monoforumSublistFor(sublistPeerId)
		: nullptr;
	const auto last = topic
		? topic->lastServerMessage()
		: sublist
		? sublist->lastServerMessage()
		: history->lastServerMessageKnown()
		? history->lastServerMessage()
		: nullptr;
	if (!last) {
		return;
	}
	const auto till = last->id;
	const auto chat = ChatKey(
		history,
		topic ? topicRootId : MsgId(),
		sublist ? sublistPeerId : PeerId());

	// Sending with a forward or a comment gets here more than once.
	static auto reported = base::flat_map<QString, MsgId>();
	auto &sent = reported[AccountKey(history) + '_' + chat];
	if (sent >= till) {
		return;
	}
	sent = till;
	ForgetHiddenRead(history, chat);

	const auto api = &history->session().api();
	if (topic) {
		api->request(MTPmessages_ReadDiscussion(
			peer->input(),
			MTP_int(topicRootId),
			MTP_int(till)
		)).send();
	} else if (sublist) {
		api->request(MTPmessages_ReadSavedHistory(
			peer->input(),
			sublist->sublistPeer()->input(),
			MTP_int(till)
		)).send();
	} else if (const auto channel = peer->asChannel()) {
		api->request(MTPchannels_ReadHistory(
			channel->inputChannel(),
			MTP_int(till)
		)).send();
	} else {
		api->request(MTPmessages_ReadHistory(
			peer->input(),
			MTP_int(till)
		)).done([=](const MTPmessages_AffectedMessages &result) {
			api->applyAffectedMessages(peer, result);
		}).send();
	}
}

void GoOffline(not_null<Main::Session*> session) {
	if (!GhostActive(GetSettings().ghostOffline)) {
		return;
	}
	base::call_delayed(kOfflineDelay, session.get(), [=] {
		// When "online" is not hidden and the window is active, we are online.
		if (!session->updates().lastWasOnline()) {
			session->api().request(MTPaccount_UpdateStatus(
				MTP_bool(true)
			)).send();
		}
	});
}

bool DelaysSending(not_null<const History*> history) {
	return GhostActive(GetSettings().ghostDelay)
		&& !history->peer->isSelf()
		&& !history->peer->starsPerMessageChecked();
}

void BeforeSending(Api::SendAction &action, const QString &text) {
	const auto history = action.history;
	auto &options = action.options;
	if (action.replaceMediaOf
		|| options.shortcutId
		|| options.welcomeTemplate) {
		return;
	}
	ReadOnAction(
		history,
		action.replyTo.topicRootId,
		action.replyTo.monoforumPeerId);
	GoOffline(&history->session());

	// Telegram can't schedule these, or they lose something when scheduled.
	if (options.scheduled
		|| options.suggest
		|| options.ttlSeconds
		|| options.starsApproved
		|| !options.stakeSeedHash.isEmpty()
		|| action.replyTo.storyId
		|| !DelaysSending(history)
		|| history->session().ephemeralMessages().wouldSendMedia(
			history->peer,
			action.replyTo,
			text)) {
		return;
	}
	options.scheduled = base::unixtime::now() + kSendDelay;
}

void BeforeSending(Api::MessageToSend &message) {
	const auto &text = message.textWithTags.text;
	if (!text.trimmed().isEmpty() || !message.webPage.url.isEmpty()) {
		BeforeSending(message.action, text);
	}
}

void RefreshDelay(Api::SendOptions &options) {
	if (options.scheduled && GhostActive(GetSettings().ghostDelay)) {
		options.scheduled = std::max(
			options.scheduled,
			base::unixtime::now() + kSendDelay);
	}
}

} // namespace Nimbo
