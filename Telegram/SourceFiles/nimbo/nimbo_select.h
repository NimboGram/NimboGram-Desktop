/*
This file is part of NimboGram, an unofficial client based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/unique_qptr.h"
#include "base/weak_ptr.h"

class History;
class QPainter;

namespace style {
struct DialogRow;
struct IconButton;
} // namespace style

namespace Dialogs {
class IndexedList;
class InnerWidget;
class Key;
} // namespace Dialogs

namespace Ui {
class PopupMenu;
class RoundCheckbox;
class RpWidget;
} // namespace Ui

namespace Ui::Menu {
struct MenuCallback;
} // namespace Ui::Menu

namespace Window {
class SessionController;
} // namespace Window

namespace Nimbo {

// Several chats selected in the chats list and the bar with their actions.
class ChatSelection final : public base::has_weak_ptr {
public:
	ChatSelection(
		not_null<Window::SessionController*> controller,
		not_null<Dialogs::InnerWidget*> inner);
	~ChatSelection();

	// Lists that never get a bar can't start a selection.
	void setupBar(
		not_null<Ui::RpWidget*> parent,
		not_null<Ui::RpWidget*> scroll);

	[[nodiscard]] bool active() const {
		return !_list.empty();
	}
	[[nodiscard]] bool contains(Dialogs::Key key) const;

	// Returns true if the click was used by the selection.
	bool click(
		not_null<Dialogs::IndexedList*> list,
		Dialogs::Key key,
		Qt::KeyboardModifiers modifiers);
	[[nodiscard]] Ui::Menu::MenuCallback wrapMenu(
		Ui::Menu::MenuCallback callback,
		not_null<Dialogs::IndexedList*> list,
		Dialogs::Key key);
	void prune(not_null<Dialogs::IndexedList*> list);
	void clear();

	void paintCheck(
		QPainter &p,
		const style::DialogRow &st,
		int outerWidth) const;

private:
	struct Action;

	[[nodiscard]] bool canSelect(
		not_null<Dialogs::IndexedList*> list,
		Dialogs::Key key) const;
	void toggle(not_null<History*> history);
	void changed();

	void createBar();
	void refreshBar();
	[[nodiscard]] std::vector<Action> actions();
	void showMenu();

	[[nodiscard]] std::vector<not_null<History*>> take();
	void markRead();
	void mute(bool muted);
	void pin(bool pinned);
	void archive(bool archived);
	void confirmDelete();

	const not_null<Window::SessionController*> _controller;
	const not_null<Dialogs::InnerWidget*> _inner;
	Ui::RpWidget *_barParent = nullptr;
	Ui::RpWidget *_scroll = nullptr;

	std::vector<not_null<History*>> _list;
	History *_last = nullptr;

	const std::unique_ptr<Ui::RoundCheckbox> _check;
	const std::unique_ptr<style::IconButton> _buttonSt;
	base::unique_qptr<Ui::RpWidget> _bar;
	base::unique_qptr<Ui::RpWidget> _barContent;
	base::unique_qptr<Ui::PopupMenu> _menu;

};

} // namespace Nimbo
