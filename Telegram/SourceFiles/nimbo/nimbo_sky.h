/*
This file is part of NimboGram, an unofficial client based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

class History;
class PeerData;

namespace Ui {
class RpWidget;
} // namespace Ui

namespace Window {
class SessionController;
} // namespace Window

namespace Nimbo {

// The halo: an arc over a userpic. Online glows, typing runs a light along
// it, a new message flashes. It replaces the green "online" dot.
[[nodiscard]] bool HaloShown();
[[nodiscard]] QColor HaloColor(bool active);
void PaintRowHalo(
	QPainter &p,
	History *history,
	not_null<PeerData*> peer,
	QRect photo,
	bool active,
	crl::time now);

// Repaints the userpics column of a chats list while halos are animated.
void SetupHaloAnimation(not_null<Ui::RpWidget*> list);

// The sky over the chats list, it changes with the time of the day.
[[nodiscard]] int SkyHeight();
[[nodiscard]] not_null<Ui::RpWidget*> CreateSky(
	not_null<Ui::RpWidget*> parent,
	not_null<Window::SessionController*> controller);

} // namespace Nimbo
