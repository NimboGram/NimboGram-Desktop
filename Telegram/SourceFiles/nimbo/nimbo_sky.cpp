/*
This file is part of NimboGram, an unofficial client based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nimbo/nimbo_sky.h"

#include "base/timer.h"
#include "base/unixtime.h"
#include "data/data_changes.h"
#include "data/data_peer_values.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "data/notify/data_notify_settings.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_send_action.h"
#include "main/main_session.h"
#include "nimbo/nimbo_ghost.h"
#include "nimbo/nimbo_settings.h"
#include "ui/effects/animation_value.h"
#include "ui/painter.h"
#include "ui/userpic_view.h"
#include "ui/widgets/buttons.h"
#include "window/window_session_controller.h"
#include "styles/style_dialogs.h"
#include "styles/style_widgets.h"

namespace Nimbo {
namespace {

// Each repaint composes the whole window again, so there are as few of them
// as the eye allows: 25 a second for a running light, 6 for the breath and
// 2 for the clouds.
constexpr auto kTick = crl::time(40);
constexpr auto kBreathTicks = 4;
constexpr auto kSkyTicks = 12;
constexpr auto kBreath = crl::time(3200);
constexpr auto kRun = crl::time(1150);
constexpr auto kFlash = crl::time(1300);
constexpr auto kFlashes = 2;
constexpr auto kNewMessage = TimeId(10);
constexpr auto kMinPhoto = 30;
constexpr auto kSkyHeight = 68;
constexpr auto kCloudsPeriod = crl::time(90'000);

// The arc takes 104 degrees around the top.
constexpr auto kArcStart = 38.;
constexpr auto kArcSpan = 104.;

enum class Halo {
	Online,
	Typing,
	Flash,
	Ghost,
};

struct SkyColors {
	QColor top;
	QColor bottom;
	bool stars = false;
};

// Where the animated halos were painted in each list.
struct Rects {
	std::vector<QRect> slow;
	std::vector<QRect> fast;
};

[[nodiscard]] base::flat_map<const QPaintDevice*, Rects> &Painted() {
	static auto result = base::flat_map<const QPaintDevice*, Rects>();
	return result;
}

// One clock for all, so that the repaints fall together.
[[nodiscard]] rpl::event_stream<int> &Ticks() {
	struct Clock {
		rpl::event_stream<int> stream;
		int tick = 0;
		base::Timer timer;
	};
	// Never destroyed: widgets may be alive while the app is closing.
	static const auto result = [] {
		const auto clock = new Clock();
		clock->timer.setCallback([=] {
			if (!anim::Disabled()) {
				clock->stream.fire_copy(++clock->tick);
			}
		});
		clock->timer.callEach(kTick);
		return clock;
	}();
	return result->stream;
}

[[nodiscard]] QPen ArcPen(QColor color, float64 width, float64 opacity) {
	color.setAlphaF(color.alphaF() * opacity);
	return QPen(color, width, Qt::SolidLine, Qt::RoundCap);
}

void PaintHalo(
		QPainter &p,
		QRectF photo,
		Halo halo,
		QColor color,
		crl::time now,
		crl::time flashStarted = 0) {
	const auto animated = !anim::Disabled();
	const auto unit = photo.width() / 46.;
	const auto add = 5. * unit;
	const auto arc = photo.marginsAdded({ add, add, add, add });
	const auto draw = [&](QPen pen, float64 from, float64 span) {
		p.setPen(pen);
		// Qt counts from three o'clock against the clock in 1/16 of degree.
		p.drawArc(
			arc,
			int(base::SafeRound((180. - from - span) * 16)),
			int(base::SafeRound(span * 16)));
	};
	const auto whole = [&](QPen pen) {
		draw(std::move(pen), kArcStart, kArcSpan);
	};
	auto hq = PainterHighQualityEnabler(p);
	p.save();
	p.setBrush(Qt::NoBrush);
	switch (halo) {
	case Halo::Online: {
		const auto phase = animated
			? (now % kBreath) / float64(kBreath)
			: 0.;
		const auto glow = 0.22 + 0.10 * std::cos(phase * 2. * M_PI);
		whole(ArcPen(color, 6.5 * unit, glow));
		whole(ArcPen(color, 2.5 * unit, 1.));
	} break;
	case Halo::Typing: {
		whole(ArcPen(color, 2.5 * unit, 0.3));
		const auto progress = animated
			? (now % kRun) / float64(kRun)
			: 0.5;
		const auto light = 34.;
		const auto from = kArcStart - light
			+ progress * (kArcSpan + light);
		const auto left = std::max(from, kArcStart);
		const auto right = std::min(from + light, kArcStart + kArcSpan);
		if (right > left) {
			draw(ArcPen(color, 3.2 * unit, 1.), left, right - left);
		}
	} break;
	case Halo::Flash: {
		const auto passed = std::max(now - flashStarted, crl::time());
		const auto progress = (passed % kFlash) / float64(kFlash);
		p.save();
		const auto center = arc.center();
		p.translate(center);
		p.scale(0.94 + 0.12 * progress, 0.94 + 0.12 * progress);
		p.translate(-center);
		whole(ArcPen(color, 7. * unit, 1. - progress));
		p.restore();
		whole(ArcPen(color, 3.2 * unit, 1.));
	} break;
	case Halo::Ghost: {
		auto pen = ArcPen(color, 1.6 * unit, 1.);
		pen.setDashPattern({ 0.1, 2.6 });
		whole(pen);
	} break;
	}
	p.restore();
}

// Zero if there is nothing to flash about.
[[nodiscard]] crl::time FlashStarted(
		not_null<History*> history,
		crl::time now) {
	struct Seen {
		MsgId last = 0;
		crl::time started = 0;
	};
	using Key = std::pair<uint64, PeerId>;
	static auto Map = base::flat_map<Key, Seen>();

	const auto item = history->lastMessageKnown()
		? history->lastMessage()
		: nullptr;
	if (!item || !item->isRegular() || anim::Disabled()) {
		return 0;
	}
	const auto key = Key{ history->session().uniqueId(), history->peer->id };
	const auto i = Map.find(key);
	if (i == end(Map)) {
		Map.emplace(key, Seen{ .last = item->id });
		return 0;
	}
	auto &seen = i->second;
	if (item->id > seen.last) {
		seen.last = item->id;
		seen.started = (!item->out()
			&& (base::unixtime::now() - item->date() < kNewMessage))
			? now
			: 0;
	}
	if (seen.started && now - seen.started >= kFlashes * kFlash) {
		seen.started = 0;
	}
	return seen.started;
}

[[nodiscard]] QColor Mix(QColor a, QColor b, float64 part) {
	return anim::color(a, b, std::clamp(part, 0., 1.));
}

[[nodiscard]] SkyColors CurrentSky() {
	const auto custom = uint32(GetSettings().skyColor.current());
	if (custom) {
		const auto top = QColor::fromRgba(custom | 0xFF000000U);
		return {
			.top = top,
			.bottom = Mix(top, QColor(0xFF, 0xFA, 0xF5), 0.45),
			.stars = (top.lightness() < 80),
		};
	}
	static const auto kNight = SkyColors{
		QColor(0x1A, 0x14, 0x30),
		QColor(0x4A, 0x2B, 0x3E),
		true,
	};
	struct Phase {
		int hour = 0;
		SkyColors colors;
	};
	static const auto kLight = std::array{
		Phase{ 0, kNight },
		Phase{ 5, { QColor(0xFF, 0xB0, 0x8A), QColor(0xFF, 0xE6, 0xB4) } },
		Phase{ 9, { QColor(0x8C, 0xC4, 0xEA), QColor(0xE4, 0xF2, 0xF7) } },
		Phase{ 17, { QColor(0xE8, 0x69, 0x4A), QColor(0xFF, 0xC0, 0x7A) } },
		Phase{ 21, kNight },
	};
	// Over a dark list it is always a night, only its shade tells the time.
	static const auto kDark = std::array{
		Phase{ 0, kNight },
		Phase{ 5, { QColor(0x2B, 0x1F, 0x45), QColor(0x7A, 0x46, 0x5C), true } },
		Phase{ 9, { QColor(0x12, 0x20, 0x40), QColor(0x2C, 0x4C, 0x70), true } },
		Phase{ 17, { QColor(0x33, 0x18, 0x2E), QColor(0x8A, 0x3F, 0x38), true } },
		Phase{ 21, kNight },
	};
	const auto &phases = (st::dialogsBg->c.lightnessF() < 0.5)
		? kDark
		: kLight;
	const auto time = QTime::currentTime();
	const auto hours = time.hour() + time.minute() / 60.;
	auto i = int(phases.size()) - 1;
	while (phases[i].hour > hours) {
		--i;
	}
	// The first half an hour of a phase is a passage from the previous one.
	const auto &now = phases[i].colors;
	const auto &was = phases[std::max(i - 1, 0)].colors;
	const auto part = (hours - phases[i].hour) * 2.;
	return {
		.top = Mix(was.top, now.top, part),
		.bottom = Mix(was.bottom, now.bottom, part),
		.stars = now.stars,
	};
}

[[nodiscard]] QPainterPath CloudPath(float64 left, float64 bottom, float64 w) {
	auto result = QPainterPath();
	result.setFillRule(Qt::WindingFill);
	const auto h = w * 0.45;
	result.addRoundedRect(
		QRectF(left, bottom - h * 0.55, w, h * 1.2),
		h * 0.3,
		h * 0.3);
	result.addEllipse(QRectF(left + w * 0.18, bottom - h, w * 0.42, w * 0.42));
	result.addEllipse(
		QRectF(left + w * 0.50, bottom - h * 0.80, w * 0.34, w * 0.34));
	return result;
}

void PaintSky(QPainter &p, QRect rect, const SkyColors &sky, crl::time now) {
	auto gradient = QLinearGradient(rect.topLeft(), rect.bottomLeft());
	gradient.setStops({ { 0., sky.top }, { 1., sky.bottom } });
	p.fillRect(rect, gradient);

	auto hq = PainterHighQualityEnabler(p);
	p.setPen(Qt::NoPen);
	const auto width = float64(rect.width());
	const auto height = float64(rect.height());
	if (sky.stars) {
		static const auto kStars = std::array{
			QPointF(0.09, 0.22),
			QPointF(0.27, 0.62),
			QPointF(0.44, 0.17),
			QPointF(0.63, 0.48),
			QPointF(0.77, 0.19),
			QPointF(0.91, 0.66),
			QPointF(0.97, 0.24),
		};
		const auto radius = style::ConvertScaleExact(1.1);
		p.setBrush(QColor(0xFF, 0xF3, 0xE2, 0xCC));
		for (const auto &star : kStars) {
			p.drawEllipse(
				QPointF(star.x() * width, star.y() * height),
				radius,
				radius);
		}
	}

	// The clouds go to the color of a light list under them.
	const auto phase = anim::Disabled()
		? 0.
		: (now % kCloudsPeriod) / float64(kCloudsPeriod);
	const auto sway = std::sin(phase * 2. * M_PI);
	const auto unit = height / kSkyHeight;
	auto cloud = st::dialogsBg->c;
	if (cloud.lightnessF() < 0.5 && !sky.stars) {
		cloud = QColor(0xFF, 0xFA, 0xF5, 0x59);
	}
	p.setBrush(cloud);
	p.drawPath(CloudPath(
		width - (118. - 9. * sway) * unit,
		height,
		96. * unit));
	cloud.setAlphaF(cloud.alphaF() * 0.65);
	p.setBrush(cloud);
	p.drawPath(CloudPath(
		width * 0.42 - (20. + 14. * sway) * unit,
		height + 8. * unit,
		78. * unit));
}

[[nodiscard]] QColor TextOn(const QColor &sky) {
	return (sky.lightnessF() < 0.45)
		? QColor(0xFF, 0xF3, 0xE2)
		: QColor(0x2A, 0x12, 0x06);
}

class Sky final : public Ui::AbstractButton {
public:
	Sky(QWidget *parent, not_null<Window::SessionController*> controller);

private:
	void paintEvent(QPaintEvent *e) override;

	const not_null<UserData*> _self;
	Ui::PeerUserpicView _view;

};

Sky::Sky(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: AbstractButton(parent)
, _self(controller->session().user()) {
	setAccessibleName(Tr(u"Ghost mode"_q, u"Режим призрака"_q));
	setClickedCallback([=] { ToggleGhost(controller); });
	const auto repaint = [=] { update(); };
	rpl::merge(
		GetSettings().ghost.changes() | rpl::to_empty,
		GetSettings().halo.changes() | rpl::to_empty,
		GetSettings().haloColor.changes() | rpl::to_empty,
		GetSettings().skyColor.changes() | rpl::to_empty,
		style::PaletteChanged(),
		controller->session().downloaderTaskFinished(),
		controller->session().changes().peerUpdates(
			_self,
			Data::PeerUpdate::Flag::Name | Data::PeerUpdate::Flag::Photo
		) | rpl::to_empty
	) | rpl::on_next(repaint, lifetime());
	Ticks().events() | rpl::on_next([=](int tick) {
		if (!(tick % kSkyTicks) && isVisible() && window()->isActiveWindow()) {
			update();
		}
	}, lifetime());
}

void Sky::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	const auto now = crl::now();
	const auto sky = CurrentSky();
	PaintSky(p, rect(), sky, now);

	const auto size = style::ConvertScale(40);
	const auto left = style::ConvertScale(14);
	const auto narrow = (width() < 4 * size);
	const auto x = narrow ? (width() - size) / 2 : left;
	const auto y = (height() - size) / 2 + style::ConvertScale(2);
	_self->paintUserpicLeft(p, _view, x, y, width(), size);
	const auto text = TextOn(sky.top);
	const auto ghost = GetSettings().ghost.current();
	if (HaloShown()) {
		PaintHalo(
			p,
			QRectF(x, y, size, size),
			ghost ? Halo::Ghost : Halo::Online,
			text,
			now);
	}
	if (narrow) {
		return;
	}
	const auto textLeft = x + size + style::ConvertScale(14);
	const auto available = width() - textLeft - left;
	const auto &name = st::semiboldFont;
	const auto &status = st::normalFont;
	const auto top = (height() - name->height - status->height) / 2;
	p.setPen(text);
	p.setFont(name);
	p.drawText(
		textLeft,
		top + name->ascent,
		name->elided(_self->name(), available));
	p.setFont(status);
	p.drawText(
		textLeft,
		top + name->height + status->ascent,
		status->elided(ghost
			? Tr(u"Ghost mode is on"_q, u"Призрак включён"_q)
			: Tr(u"You are online"_q, u"Вы в сети"_q), available));
}

} // namespace

bool HaloShown() {
	return GetSettings().halo.current();
}

QColor HaloColor(bool active) {
	const auto custom = uint32(GetSettings().haloColor.current());
	const auto color = custom
		? QColor::fromRgba(custom | 0xFF000000U)
		: (st::dialogsBg->c.lightnessF() < 0.5)
		? QColor(0xFF, 0xA4, 0x5C)
		: QColor(0xF2, 0x6A, 0x12);
	if (!active) {
		return color;
	}
	// Orange on the orange selected chat would not be seen.
	const auto bg = st::dialogsBgActive->c;
	const auto distance = std::abs(color.red() - bg.red())
		+ std::abs(color.green() - bg.green())
		+ std::abs(color.blue() - bg.blue());
	return (distance > 180) ? color : QColor(0xFF, 0xFA, 0xF5);
}

void PaintRowHalo(
		QPainter &p,
		History *history,
		not_null<PeerData*> peer,
		QRect photo,
		bool active,
		crl::time now) {
	if (!HaloShown()
		|| peer->isSelf()
		|| photo.width() < style::ConvertScale(kMinPhoto)) {
		return;
	}
	const auto user = peer->asUser();
	// In a busy group it would never stop: only if its sound is on.
	const auto lively = history
		&& (user || !history->owner().notifySettings().isMuted(
			not_null<Data::Thread*>(history)));
	const auto typing = lively
		&& !history->sendActionPainter()->actionText().isEmpty();
	const auto flash = lively ? FlashStarted(not_null(history), now) : 0;
	if (!typing && !flash && !(user && Data::IsUserOnline(user))) {
		return;
	}
	PaintHalo(
		p,
		QRectF(photo),
		flash ? Halo::Flash : typing ? Halo::Typing : Halo::Online,
		HaloColor(active),
		now,
		flash);
	if (!anim::Disabled() && p.device()->devType() == QInternal::Widget) {
		const auto add = photo.width() / 4;
		const auto rect = p.worldTransform().mapRect(photo).marginsAdded(
			{ add, add, add, add });
		auto &rects = Painted()[p.device()];
		auto &list = (flash || typing) ? rects.fast : rects.slow;
		if (!ranges::contains(list, rect)) {
			list.push_back(rect);
		}
	}
}

void SetupHaloAnimation(not_null<Ui::RpWidget*> list) {
	const auto device = static_cast<const QPaintDevice*>(list.get());
	const auto active = list->lifetime().make_state<bool>(false);
	Ticks().events() | rpl::on_next([=](int tick) {
		const auto now = list->isVisible() && list->window()->isActiveWindow();
		if (now && !std::exchange(*active, now)) {
			list->update();
		}
		*active = now;
		const auto i = now ? Painted().find(device) : end(Painted());
		if (i == end(Painted())) {
			return;
		}
		// A halo that is still shown puts itself back when it is painted.
		for (const auto &rect : base::take(i->second.fast)) {
			list->update(rect);
		}
		if (!(tick % kBreathTicks)) {
			for (const auto &rect : base::take(i->second.slow)) {
				list->update(rect);
			}
		}
	}, list->lifetime());
	list->lifetime().add([=] { Painted().remove(device); });
	rpl::merge(
		GetSettings().halo.changes() | rpl::to_empty,
		GetSettings().haloColor.changes() | rpl::to_empty
	) | rpl::on_next([=] { list->update(); }, list->lifetime());
}

int SkyHeight() {
	return GetSettings().sky.current() ? style::ConvertScale(kSkyHeight) : 0;
}

not_null<Ui::RpWidget*> CreateSky(
		not_null<Ui::RpWidget*> parent,
		not_null<Window::SessionController*> controller) {
	return Ui::CreateChild<Sky>(parent.get(), controller);
}

} // namespace Nimbo
