/*
This file is part of NimboGram, an unofficial client based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nimbo/nimbo_select.h"

#include "api/api_chat_filters.h"
#include "apiwrap.h"
#include "base/call_delayed.h"
#include "base/event_filter.h"
#include "core/application.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_chat_filters.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "data/notify/data_notify_settings.h"
#include "data/notify/data_peer_notify_settings.h"
#include "dialogs/dialogs_indexed_list.h"
#include "dialogs/dialogs_inner_widget.h"
#include "history/history.h"
#include "lang/lang_keys.h"
#include "main/main_session.h"
#include "menu/menu_mark_as_read.h"
#include "mtproto/mtp_instance.h"
#include "nimbo/nimbo_settings.h"
#include "nimbo/nimbo_sky.h"
#include "ui/boxes/confirm_box.h"
#include "ui/effects/round_checkbox.h"
#include "ui/widgets/menu/menu_add_action_callback.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/tooltip.h"
#include "window/window_peer_menu.h"
#include "window/window_session_controller.h"
#include "styles/style_chat.h"
#include "styles/style_dialogs.h"
#include "styles/style_info.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_widgets.h"

#include <QtGui/QKeyEvent>
#include <QtWidgets/QApplication>

namespace Nimbo {
namespace {

using Histories = std::vector<not_null<History*>>;

constexpr auto kRequestDelay = crl::time(300);
constexpr auto kFloodPause = 30 * crl::time(1000);
constexpr auto kActionsCount = 5;

enum class Removal {
	Delete,
	Leave,
	SkipOwn,
	Skip,
};

[[nodiscard]] Removal RemovalFor(not_null<History*> history) {
	const auto peer = history->peer;
	if (const auto user = peer->asUser()) {
		return user->isSelf() ? Removal::Skip : Removal::Delete;
	} else if (const auto chat = peer->asChat()) {
		return chat->amCreator() ? Removal::SkipOwn : Removal::Leave;
	}
	const auto channel = peer->asChannel();
	return !channel
		? Removal::Skip
		: channel->amCreator()
		? Removal::SkipOwn
		: (channel->amParticipant()
			&& channel->amIn()
			&& !history->amMonoforumAdmin())
		? Removal::Leave
		: Removal::Skip;
}

// The same conditions as in the context menu of one chat.
[[nodiscard]] bool CanPin(not_null<History*> history) {
	const auto info = history->communityListInfo();
	return history->folderKnown()
		&& !history->fixedOnTopIndex()
		&& !(info && info->collapsedInDialogs());
}

[[nodiscard]] bool CanMarkRead(not_null<History*> history) {
	return MarkAsReadMenu::IsUnreadThread(history)
		&& history->canToggleUnread(true);
}

[[nodiscard]] bool CanMute(not_null<History*> history) {
	return !history->peer->isSelf();
}

[[nodiscard]] bool CanArchive(not_null<History*> history) {
	return history->folderKnown()
		&& Window::CanArchive(history, history->peer);
}

// Outlives the window: only the end of the session stops it.
struct Queue {
	Histories list;
	Fn<void(not_null<History*>)> step;
	Fn<void()> done;
	int index = 0;
	crl::time pausedTill = 0;
	rpl::lifetime lifetime;
};

void RunNext(
		not_null<Main::Session*> session,
		std::shared_ptr<Queue> queue) {
	const auto wait = queue->pausedTill - crl::now();
	if (wait <= 0) {
		if (queue->index == int(queue->list.size())) {
			if (queue->done) {
				queue->done();
			}
			return;
		}
		queue->step(queue->list[queue->index++]);
	}
	base::call_delayed(std::max(wait, kRequestDelay), session, [=] {
		RunNext(session, queue);
	});
}

void RunOneByOne(
		not_null<Main::Session*> session,
		Histories list,
		Fn<void(not_null<History*>)> step,
		Fn<void()> done = nullptr) {
	const auto queue = std::make_shared<Queue>();
	queue->list = std::move(list);
	queue->step = std::move(step);
	queue->done = std::move(done);

	// MTP repeats the request itself after FLOOD_WAIT,
	// here we only stop adding new ones to it.
	session->mtp().floodDelayedRequests(
	) | rpl::on_next([raw = queue.get()] {
		raw->pausedTill = crl::now() + kFloodPause;
	}, queue->lifetime);

	RunNext(session, queue);
}

template <typename Predicate>
[[nodiscard]] Histories Filtered(Histories list, Predicate predicate) {
	list.erase(
		ranges::remove_if(list, [&](not_null<History*> history) {
			return !predicate(history);
		}),
		end(list));
	return list;
}

} // namespace

struct ChatSelection::Action {
	QString text;
	const style::icon *icon = nullptr;
	Fn<void()> handler;
};

ChatSelection::ChatSelection(
	not_null<Window::SessionController*> controller,
	not_null<Dialogs::InnerWidget*> inner)
: _controller(controller)
, _inner(inner)
, _check(std::make_unique<Ui::RoundCheckbox>(
	st::defaultPeerListCheck,
	[] {}))
, _buttonSt(std::make_unique<style::IconButton>(st::dialogsMenuToggle)) {
	_check->setChecked(true, anim::type::instant);

	// Five actions and a counter should fit the narrowest wide column.
	const auto size = _buttonSt->width - st::dialogsFilterSkip;
	_buttonSt->width = size;
	_buttonSt->rippleAreaSize = size;
	_buttonSt->rippleAreaPosition = QPoint(
		0,
		(_buttonSt->height - size) / 2);
	_buttonSt->iconPosition = QPoint(-1, -1);
}

ChatSelection::~ChatSelection() = default;

void ChatSelection::setupBar(
		not_null<Ui::RpWidget*> parent,
		not_null<Ui::RpWidget*> scroll) {
	_barParent = parent;
	_scroll = scroll;
}

bool ChatSelection::contains(Dialogs::Key key) const {
	const auto history = key.history();
	return history && ranges::contains(_list, not_null(history));
}

bool ChatSelection::canSelect(
		not_null<Dialogs::IndexedList*> list,
		Dialogs::Key key) const {
	const auto history = key.history();
	const auto channel = history ? history->peer->asChannel() : nullptr;
	return _barParent
		&& history
		&& (_inner->state() == Dialogs::WidgetState::Default)
		&& !history->useTopPromotion()
		&& !(channel && channel->isCommunity())
		&& list->getRow(key);
}

void ChatSelection::toggle(not_null<History*> history) {
	const auto i = ranges::find(_list, history);
	if (i == end(_list)) {
		_list.push_back(history);
		_last = history;
	} else {
		_list.erase(i);
		if (_last == history) {
			_last = nullptr;
		}
	}
	changed();
}

bool ChatSelection::click(
		not_null<Dialogs::IndexedList*> list,
		Dialogs::Key key,
		Qt::KeyboardModifiers modifiers) {
	const auto range = (modifiers & Qt::ShiftModifier);
	if ((modifiers & Qt::ControlModifier) // Opens in a new window.
		|| (!active() && !range)
		|| !key.history()) {
		return false;
	} else if (!canSelect(list, key)) {
		return active();
	}
	const auto from = (range && _last)
		? list->getRow(Dialogs::Key(_last))
		: nullptr;
	if (!from) {
		toggle(key.history());
		return true;
	}
	const auto till = list->getRow(key);
	const auto top = std::min(from->index(), till->index());
	const auto bottom = std::max(from->index(), till->index());
	for (auto i = top; i <= bottom; ++i) {
		const auto now = (*(list->cbegin() + i))->key();
		if (canSelect(list, now) && !contains(now)) {
			_list.push_back(now.history());
		}
	}
	_last = key.history();
	changed();
	return true;
}

Ui::Menu::MenuCallback ChatSelection::wrapMenu(
		Ui::Menu::MenuCallback callback,
		not_null<Dialogs::IndexedList*> list,
		Dialogs::Key key) {
	if (!canSelect(list, key)) {
		return callback;
	}
	const auto history = not_null(key.history());
	const auto select = crl::guard(this, [=] { toggle(history); });
	const auto text = contains(key)
		? Tr(u"Deselect"_q, u"Снять выбор"_q)
		: Tr(u"Select"_q, u"Выбрать"_q);
	using Args = Ui::Menu::MenuCallback::Args;
	return Ui::Menu::MenuCallback([=](Args &&args) {
		// Goes first in the main part, below the "new window" item.
		const auto mainPartStarts = (args.addTopShift != 0);
		const auto result = callback(std::move(args));
		if (mainPartStarts) {
			callback(text, select, &st::menuIconSelect);
		}
		return result;
	});
}

void ChatSelection::prune(not_null<Dialogs::IndexedList*> list) {
	const auto was = _list.size();
	_list = Filtered(std::move(_list), [&](not_null<History*> history) {
		return list->getRow(Dialogs::Key(history)) != nullptr;
	});
	if (_list.size() != was) {
		changed();
	}
}

void ChatSelection::clear() {
	if (active()) {
		_list.clear();
		changed();
	}
}

void ChatSelection::changed() {
	if (!active()) {
		_last = nullptr;
		_menu = nullptr;
		_barContent = nullptr;
		_bar = nullptr;
	} else if (!_bar) {
		createBar();
	} else {
		refreshBar();
	}
	_inner->update();
}

void ChatSelection::paintCheck(
		QPainter &p,
		const style::DialogRow &st,
		int outerWidth) const {
	const auto shift = st.photoSize
		- st::defaultPeerListCheck.size
		+ st::lineWidth * 2;
	_check->paint(
		p,
		st.padding.left() + shift,
		st.padding.top() + shift,
		outerWidth);
}

void ChatSelection::createBar() {
	_bar = base::make_unique_q<Ui::RpWidget>(_barParent);
	const auto raw = _bar.get();
	raw->paintOn([=](QPainter &p) {
		p.fillRect(raw->rect(), st::dialogsBg);
	});

	_scroll->widthValue(
	) | rpl::on_next([=](int width) {
		raw->setGeometry(0, SkyHeight(), width, st::topBarHeight);
		refreshBar();
	}, raw->lifetime());

	_scroll->shownValue(
	) | rpl::on_next([=](bool shown) {
		raw->setVisible(shown);
		if (shown) {
			raw->raise();
		}
	}, raw->lifetime());

	// The focus usually stays in the message field of the opened chat.
	base::install_event_filter(raw, qApp, [=](not_null<QEvent*> e) {
		if (e->type() != QEvent::KeyPress
			|| static_cast<QKeyEvent*>(e.get())->key() != Qt::Key_Escape
			|| !raw->isVisible()
			|| !raw->isActiveWindow()
			|| _controller->isLayerShown()
			|| QApplication::activePopupWidget()) {
			return base::EventFilterResult::Continue;
		}
		crl::on_main(this, [=] { clear(); });
		return base::EventFilterResult::Cancel;
	});
}

void ChatSelection::refreshBar() {
	_menu = nullptr;
	_barContent = base::make_unique_q<Ui::RpWidget>(_bar.get());
	const auto content = _barContent.get();
	content->setGeometry(_bar->rect());

	const auto width = content->width();
	const auto button = _buttonSt->width;
	const auto top = (content->height() - _buttonSt->height) / 2;
	const auto skip = st::defaultDialogRow.padding.left() / 2;
	const auto add = [&](
			const QString &text,
			const style::icon *icon,
			Fn<void()> handler) {
		const auto result = Ui::CreateChild<Ui::IconButton>(
			content,
			*_buttonSt);
		result->setIconOverride(icon, icon);
		result->setAccessibleName(text);
		Ui::InstallTooltip(result, [=] { return text; });
		result->setClickedCallback([=] {
			// The handler may destroy the bar with this button.
			crl::on_main(this, handler);
		});
		return result;
	};

	const auto count = QString::number(_list.size());
	const auto label = Ui::CreateChild<Ui::FlatLabel>(
		content,
		count,
		st::infoTopBarTitle);
	label->setAttribute(Qt::WA_TransparentForMouseEvents);

	const auto needed = 2 * skip
		+ (1 + kActionsCount) * button
		+ label->width();
	if (width < needed) {
		const auto menu = add(
			Tr(u"Selected chats: "_q, u"Выбрано чатов: "_q) + count,
			&st::infoTopBarMenu.icon,
			[=] { showMenu(); });
		menu->moveToLeft((width - button) / 2, top, width);
		label->hide();
	} else {
		const auto close = add(
			tr::lng_cancel(tr::now),
			&st::infoTopBarClose.icon,
			[=] { clear(); });
		close->moveToLeft(skip, top, width);
		label->moveToLeft(
			skip + button,
			(content->height() - label->height()) / 2,
			width);

		const auto list = actions();
		auto left = width - skip - int(list.size()) * button;
		for (const auto &action : list) {
			const auto item = add(action.text, action.icon, action.handler);
			item->moveToLeft(left, top, width);
			left += button;
		}
	}
	content->show();
}

void ChatSelection::showMenu() {
	if (!_bar) {
		return;
	}
	_menu = base::make_unique_q<Ui::PopupMenu>(
		_bar.get(),
		st::popupMenuWithIcons);
	_menu->addAction(
		Tr(u"Selected chats: "_q, u"Выбрано чатов: "_q)
			+ QString::number(_list.size()),
		[] {},
		&st::menuIconSelect);
	const auto add = [&](
			const QString &text,
			const style::icon *icon,
			Fn<void()> handler) {
		_menu->addAction(text, [=] { crl::on_main(this, handler); }, icon);
	};
	for (const auto &action : actions()) {
		add(action.text, action.icon, action.handler);
	}
	add(tr::lng_cancel(tr::now), &st::menuIconCancel, [=] { clear(); });
	_menu->popup(QCursor::pos());
}

auto ChatSelection::actions() -> std::vector<Action> {
	auto result = std::vector<Action>();
	const auto filterId = _inner->filterId();
	const auto settings = &_controller->session().data().notifySettings();

	if (ranges::any_of(_list, CanMarkRead)) {
		result.push_back({
			tr::lng_context_mark_read(tr::now),
			&st::menuIconMarkRead,
			[=] { markRead(); },
		});
	}
	if (ranges::any_of(_list, CanMute)) {
		const auto muted = ranges::any_of(_list, [&](
				not_null<History*> history) {
			return CanMute(history)
				&& !settings->isMuted(not_null<Data::Thread*>(history));
		});
		result.push_back({
			(muted
				? tr::lng_context_mute(tr::now)
				: tr::lng_context_unmute(tr::now)),
			muted ? &st::menuIconMute : &st::menuIconUnmute,
			[=] { mute(muted); },
		});
	}
	if (ranges::any_of(_list, CanPin)) {
		const auto pinned = ranges::any_of(_list, [&](
				not_null<History*> history) {
			return CanPin(history) && !history->isPinnedDialog(filterId);
		});
		result.push_back({
			(pinned
				? tr::lng_context_pin_to_top(tr::now)
				: tr::lng_context_unpin_from_top(tr::now)),
			pinned ? &st::menuIconPin : &st::menuIconUnpin,
			[=] { pin(pinned); },
		});
	}
	if (ranges::any_of(_list, CanArchive)) {
		const auto archived = ranges::any_of(_list, [](
				not_null<History*> history) {
			return CanArchive(history) && !Window::IsArchived(history);
		});
		result.push_back({
			(archived
				? tr::lng_archived_add(tr::now)
				: tr::lng_archived_remove(tr::now)),
			archived ? &st::menuIconArchive : &st::menuIconUnarchive,
			[=] { archive(archived); },
		});
	}
	result.push_back({
		tr::lng_box_delete(tr::now),
		&st::menuIconDelete,
		[=] { confirmDelete(); },
	});
	return result;
}

std::vector<not_null<History*>> ChatSelection::take() {
	auto result = base::take(_list);
	changed();
	return result;
}

void ChatSelection::markRead() {
	for (const auto &history : take()) {
		if (CanMarkRead(history)) {
			MarkAsReadMenu::MarkAsReadThread(history);
		}
	}
}

void ChatSelection::mute(bool muted) {
	const auto session = &_controller->session();
	const auto settings = &session->data().notifySettings();
	RunOneByOne(session, Filtered(take(), [&](not_null<History*> history) {
		const auto thread = not_null<Data::Thread*>(history);
		return CanMute(history) && (settings->isMuted(thread) != muted);
	}), [=](not_null<History*> history) {
		settings->update(not_null<Data::Thread*>(history), muted
			? Data::MuteValue{ .forever = true }
			: Data::MuteValue{ .unmute = true });
	});
}

void ChatSelection::pin(bool pinned) {
	const auto filterId = _inner->filterId();
	const auto session = &_controller->session();
	const auto owner = &session->data();
	auto list = Filtered(take(), [&](not_null<History*> history) {
		return CanPin(history)
			&& (history->isPinnedDialog(filterId) != pinned);
	});

	// Each pinned chat goes to the top, so the first selected goes last.
	ranges::reverse(list);
	if (list.empty()) {
		return;
	} else if (!filterId) {
		for (const auto &history : list) {
			Window::TogglePinnedThread(
				_controller,
				history,
				filterId,
				nullptr);
			if (history->isPinnedDialog(filterId) != pinned) {
				break; // The box about the limit is shown.
			}
		}
		return;
	} else if (!ranges::contains(
			owner->chatsFilters().list(),
			filterId,
			&Data::ChatFilter::id)) {
		_controller->showToast(tr::lng_cant_do_this(tr::now));
		return;
	}

	// The whole folder is saved by one request.
	auto limited = (History*)nullptr;
	for (const auto &history : list) {
		if (pinned && !owner->pinnedCanPin(filterId, history)) {
			limited = history;
			break;
		}
		owner->setChatPinned(history, filterId, pinned);
	}
	Api::SaveNewFilterPinned(session, filterId);
	if (limited) {
		// Shows the box about the limit.
		Window::TogglePinnedThread(_controller, limited, filterId, nullptr);
	}
}

void ChatSelection::archive(bool archived) {
	const auto session = &_controller->session();
	const auto weak = base::make_weak(_controller);
	auto list = Filtered(take(), [&](not_null<History*> history) {
		return CanArchive(history)
			&& (Window::IsArchived(history) != archived);
	});
	const auto count = int(list.size());
	RunOneByOne(session, std::move(list), [=](not_null<History*> history) {
		session->api().toggleHistoryArchived(history, archived, [] {});
	}, [=] {
		if (const auto strong = weak.get()) {
			strong->showToast((archived
				? Tr(u"Chats archived: %1"_q, u"Чатов убрано в архив: %1"_q)
				: Tr(
					u"Chats unarchived: %1"_q,
					u"Чатов возвращено из архива: %1"_q)).arg(count));
		}
	});
}

void ChatSelection::confirmDelete() {
	if (!active() || _controller->showFrozenError()) {
		return;
	}
	const auto count = [&](Removal type) {
		return int(ranges::count(_list, type, RemovalFor));
	};
	const auto deleted = count(Removal::Delete);
	const auto left = count(Removal::Leave);

	auto lines = QStringList();
	const auto add = [&](int count, const QString &text) {
		if (count) {
			lines.push_back(text.arg(count));
		}
	};
	add(deleted, Tr(
		u"Private chats and bots: %1. The messages will be deleted only "
		"for you, the other side will keep them."_q,
		u"Личные чаты и боты: %1. Переписка удалится только у вас, "
		"у собеседника она останется."_q));
	add(left, Tr(
		u"Groups and channels: %1. You will leave them."_q,
		u"Группы и каналы: %1. Вы из них выйдете."_q));
	add(count(Removal::SkipOwn), Tr(
		u"Your own groups and channels: %1. They will be skipped, "
		"delete them one by one."_q,
		u"Ваши собственные группы и каналы: %1. Они будут пропущены, "
		"их можно удалить только по одному."_q));
	add(count(Removal::Skip), Tr(
		u"Saved Messages and chats that can't be left: %1. "
		"They will be skipped."_q,
		u"Избранное и чаты, из которых нельзя выйти: %1. "
		"Они будут пропущены."_q));

	const auto total = deleted + left;
	if (!total) {
		_controller->show(Ui::MakeInformBox(lines.join(u"\n\n"_q)));
		return;
	}
	lines.push_back(Tr(
		u"This can't be undone."_q,
		u"Отменить это будет нельзя."_q));

	const auto session = &_controller->session();
	const auto weak = base::make_weak(_controller);
	const auto removable = [](not_null<History*> history) {
		const auto type = RemovalFor(history);
		return (type == Removal::Delete) || (type == Removal::Leave);
	};
	const auto list = Filtered(_list, removable);
	const auto processed = std::make_shared<int>(0);
	const auto step = [=](not_null<History*> history) {
		// Something could change since the confirmation.
		if (!removable(history) || !history->inChatList()) {
			return;
		}
		++*processed;
		Core::App().closeChatFromWindows(history->peer);
		session->api().deleteConversation(history->peer, false);
	};
	const auto done = [=] {
		if (const auto strong = weak.get()) {
			strong->showToast(Tr(
				u"Chats deleted: %1"_q,
				u"Удалено чатов: %1"_q).arg(*processed));
		}
	};
	Fn<void(Fn<void()>)> confirmed = crl::guard(this, [=](
			Fn<void()> close) {
		clear();
		RunOneByOne(session, list, step, done);
		close();
	});
	_controller->show(Ui::MakeConfirmBox({
		.text = lines.join(u"\n\n"_q),
		.confirmed = std::move(confirmed),
		.confirmText = tr::lng_box_delete(),
		.confirmStyle = &st::attentionBoxButton,
		.title = Tr(
			u"Delete chats: %1"_q,
			u"Удалить чаты: %1"_q).arg(total),
	}));
}

} // namespace Nimbo
