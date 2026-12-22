/*
This file is part of NimboGram, an unofficial client based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nimbo/nimbo_settings_ui.h"

#include "base/unixtime.h"
#include "core/application.h"
#include "core/file_utilities.h"
#include "lang/lang_keys.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "nimbo/nimbo_filters.h"
#include "nimbo/nimbo_kept.h"
#include "nimbo/nimbo_plus.h"
#include "nimbo/nimbo_settings.h"
#include "nimbo/nimbo_sky.h"
#include "settings/sections/settings_chat.h"
#include "settings/sections/settings_main.h"
#include "settings/settings_builder.h"
#include "settings/settings_common_session.h"
#include "ui/boxes/confirm_box.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/text/format_values.h"
#include "ui/ui_utility.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/color_editor.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"

#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"

#include <QtCore/QDir>

namespace Nimbo {
namespace {

using ::Settings::Builder::BuildHelper;
using ::Settings::Builder::SearchEntry;
using ::Settings::Builder::SectionBuilder;
using ::Settings::Builder::WidgetContext;

enum class PageType {
	Root,
	Ghost,
	Spy,
	Look,
};

// The first one is the color of the theme, the rest are as on Android.
constexpr auto kMarkColors = std::array<uint32, 8>{
	0U,
	0xFFFF0000U,
	0xFFE53935U,
	0xFFD81B60U,
	0xFFC026D3U,
	0xFF9333EAU,
	0xFF5B4BDBU,
	0xFF2563EBU,
};

constexpr auto kHaloColors = std::array<uint32, 8>{
	0U,
	0xFFFFC94DU,
	0xFFFF5C5CU,
	0xFFFF6FB1U,
	0xFFA878FFU,
	0xFF5B8CFFU,
	0xFF35B8D6U,
	0xFF3DBB6BU,
};

constexpr auto kSkyColors = std::array<uint32, 8>{
	0U,
	0xFFFFB08AU,
	0xFFE8694AU,
	0xFFD983A6U,
	0xFF8F7AD1U,
	0xFF8CC4EAU,
	0xFF7DBFA0U,
	0xFF1A1430U,
};

const auto kDatabaseExtension = u".db"_q;

[[nodiscard]] rpl::producer<QString> Text(QString english, QString russian) {
	return rpl::single(rpl::empty) | rpl::then(
		Lang::Updated()
	) | rpl::map([=] {
		return Tr(english, russian);
	});
}

[[nodiscard]] QString PageTitle(PageType type) {
	switch (type) {
	case PageType::Root: return u"NimboGram"_q;
	case PageType::Ghost: return Tr(u"Ghost mode"_q, u"Режим призрака"_q);
	case PageType::Spy: return Tr(u"Spy"_q, u"Шпион"_q);
	case PageType::Look: return Tr(u"Customization"_q, u"Кастомизация"_q);
	}
	Unexpected("Type in Nimbo::PageTitle.");
}

[[nodiscard]] rpl::producer<QString> PageTitleValue(PageType type) {
	return rpl::single(rpl::empty) | rpl::then(
		Lang::Updated()
	) | rpl::map([=] {
		return PageTitle(type);
	});
}

[[nodiscard]] const BuildHelper &PageMeta(PageType type);

template <PageType kType>
class Page final : public ::Settings::Section<Page<kType>> {
public:
	Page(QWidget *parent, not_null<Window::SessionController*> controller)
	: ::Settings::Section<Page<kType>>(parent, controller) {
		const auto content = Ui::CreateChild<Ui::VerticalLayout>(this);
		this->build(content, PageMeta(kType).build);
		Ui::ResizeFitChild(this, content);
	}

	[[nodiscard]] rpl::producer<QString> title() override {
		return PageTitleValue(kType);
	}

};

class MarkColor final : public Ui::AbstractButton {
public:
	MarkColor(QWidget *parent, Setting<int> &setting, uint32 color);

private:
	void paintEvent(QPaintEvent *e) override;

	Setting<int> &_setting;
	const uint32 _color = 0;

};

MarkColor::MarkColor(
	QWidget *parent,
	Setting<int> &setting,
	uint32 color)
: AbstractButton(parent)
, _setting(setting)
, _color(color) {
	setAccessibleName(color
		? QColor::fromRgba(color).name()
		: Tr(u"Color of the theme"_q, u"Цвет темы"_q));
	setClickedCallback([=] {
		_setting.set(int(_color));
	});
	_setting.changes() | rpl::on_next([=] {
		update();
	}, lifetime());
}

void MarkColor::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	auto hq = PainterHighQualityEnabler(p);
	const auto color = _color
		? QColor::fromRgba(_color)
		: st::windowSubTextFg->c;
	const auto line = st::lineWidth * 2.;
	const auto circle = QRectF(rect()).marginsRemoved(
		{ line, line, line, line });
	p.setPen(Qt::NoPen);
	p.setBrush(color);
	if (uint32(_setting.current()) != _color) {
		p.drawEllipse(circle);
		return;
	}
	const auto inner = 2. * line;
	p.drawEllipse(circle.marginsRemoved({ inner, inner, inner, inner }));
	p.setPen(QPen(color, line));
	p.setBrush(Qt::NoBrush);
	p.drawEllipse(circle);
}

[[nodiscard]] object_ptr<Ui::RpWidget> CreateMarkColors(
		not_null<QWidget*> parent,
		Setting<int> &setting,
		const std::array<uint32, 8> &colors) {
	const auto size = st::settingsButtonNoIcon.height
		+ st::settingsButtonNoIcon.padding.top();
	auto result = object_ptr<Ui::FixedHeightWidget>(parent, size);
	const auto raw = result.data();
	auto buttons = std::vector<not_null<MarkColor*>>();
	for (const auto color : colors) {
		const auto button = Ui::CreateChild<MarkColor>(raw, setting, color);
		button->resize(size, size);
		buttons.push_back(button);
	}
	raw->widthValue() | rpl::on_next([=](int width) {
		const auto skip = st::settingsButtonNoIcon.padding.left();
		const auto step = std::min(
			(width - 2 * skip - size) / int(buttons.size() - 1),
			size * 3 / 2);
		auto left = skip;
		for (const auto &button : buttons) {
			button->moveToLeft(left, 0, width);
			left += step;
		}
	}, raw->lifetime());
	return result;
}

void AddToggle(
		SectionBuilder &builder,
		const QString &id,
		Setting<bool> &setting,
		rpl::producer<QString> title) {
	const auto button = builder.addButton({
		.id = u"nimbo/"_q + id,
		.title = std::move(title),
		.st = &st::settingsButtonNoIcon,
		.toggled = setting.value(),
	});
	if (button) {
		button->toggledChanges(
		) | rpl::on_next([value = &setting](bool toggled) {
			value->set(toggled);
		}, button->lifetime());
	}
}

void OwnColorBox(
		not_null<Ui::GenericBox*> box,
		Setting<int> &setting,
		QColor current,
		const QString &title) {
	const auto editor = box->addRow(object_ptr<ColorEditor>(
		box,
		ColorEditor::Mode::HSL,
		current));
	const auto save = [=, value = &setting] {
		value->set(int(editor->color().rgb() | 0xFF000000U));
		box->closeBox();
	};
	editor->submitRequests() | rpl::on_next(save, editor->lifetime());
	box->setFocusCallback([=] { editor->setInnerFocus(); });
	box->addButton(tr::lng_settings_save(), save);
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
	box->setTitle(rpl::single(title));
	box->setWidth(editor->width());
}

void AddColors(
		SectionBuilder &builder,
		const QString &id,
		Setting<int> &setting,
		const std::array<uint32, 8> &colors,
		QString english,
		QString russian,
		Fn<QColor()> current) {
	builder.add([&](const WidgetContext &ctx) {
		return SectionBuilder::WidgetToAdd{
			.widget = CreateMarkColors(ctx.container, setting, colors),
		};
	}, [=] {
		return SearchEntry{
			.id = u"nimbo/"_q + id,
			.title = Tr(english, russian),
		};
	});
	const auto controller = builder.controller();
	builder.addButton({
		.id = u"nimbo/"_q + id + u"_own"_q,
		.title = Text(english, russian),
		.st = &st::settingsButtonNoIcon,
		.onClick = [=, value = &setting] {
			controller->show(Box([=](not_null<Ui::GenericBox*> box) {
				OwnColorBox(box, *value, current(), Tr(english, russian));
			}));
		},
	});
}

void AddAbout(SectionBuilder &builder, rpl::producer<QString> text) {
	builder.addSkip();
	builder.addDividerText(std::move(text));
	builder.addSkip();
}

void FiltersBox(not_null<Ui::GenericBox*> box) {
	box->setTitle(Text(u"Message filters"_q, u"Фильтры сообщений"_q));
	box->setWidth(st::boxWideWidth);
	box->addRow(object_ptr<Ui::FlatLabel>(
		box,
		Text(
			u"A message is hidden when its text contains one of these words "
			"or phrases. Write a regular expression between slashes: "
			"/regex/\n\nFilters hide incoming messages in chats and their "
			"notifications. Your own messages are never hidden."_q,
			u"Сообщение скрывается, если в его тексте есть одно из этих слов "
			"или фраз. Регулярное выражение пишется между косыми чертами: "
			"/regex/\n\nФильтры скрывают входящие сообщения в чатах "
			"и уведомления о них. Свои сообщения не скрываются."_q),
		st::boxLabel));
	const auto field = box->addRow(object_ptr<Ui::InputField>(
		box,
		st::newGroupDescription,
		Ui::InputField::Mode::MultiLine,
		Text(u"One rule per line"_q, u"Одно правило на строку"_q),
		GetSettings().filters.current()));
	field->setSubmitSettings(Ui::InputField::SubmitSettings::None);
	box->setFocusCallback([=] {
		field->setFocusFast();
	});
	box->addButton(tr::lng_settings_save(), [=] {
		const auto wrong = SaveFilters(field->getLastText());
		if (wrong.isEmpty()) {
			box->closeBox();
			return;
		}
		field->showError();
		box->uiShow()->showToast(Tr(
			u"This regular expression has a mistake: %1"_q,
			u"В этом регулярном выражении ошибка: %1"_q).arg(wrong));
	});
	box->addButton(tr::lng_cancel(), [=] { box->closeBox(); });
}

[[nodiscard]] QString PlusLabel(UserId userId) {
	const auto until = PlusUntil(userId);
	if (until == kPlusForever) {
		return Tr(u"forever"_q, u"навсегда"_q);
	} else if (!HasPlus(userId)) {
		return Tr(u"not active"_q, u"не активен"_q);
	}
	return Tr(u"until %1"_q, u"до %1"_q).arg(
		langDayOfMonthFull(base::unixtime::parse(until).date()));
}

void BuildRoot(SectionBuilder &builder) {
	const auto controller = builder.controller();
	const auto userId = builder.session()->userId();
	const auto showOther = builder.showOther();

	builder.addSkip();
	builder.addButton({
		.title = PageTitleValue(PageType::Ghost),
		.icon = { &st::menuIconStealth },
		.label = rpl::combine(
			GetSettings().ghost.value(),
			PageTitleValue(PageType::Ghost)
		) | rpl::map([](bool enabled, const QString &) {
			return enabled
				? Tr(u"On"_q, u"Вкл."_q)
				: Tr(u"Off"_q, u"Выкл."_q);
		}),
		.onClick = [=] { showOther(Page<PageType::Ghost>::Id()); },
	});
	builder.addSectionButton({
		.title = PageTitleValue(PageType::Spy),
		.targetSection = Page<PageType::Spy>::Id(),
		.icon = { &st::menuIconLock },
	});
	builder.addButton({
		.id = u"nimbo/filters"_q,
		.title = Text(u"Message filters"_q, u"Фильтры сообщений"_q),
		.icon = { &st::menuIconTagFilter },
		.onClick = [=] { controller->show(Box(FiltersBox)); },
		.keywords = { u"regex"_q, u"hide"_q, u"words"_q },
	});
	builder.addSectionButton({
		.title = PageTitleValue(PageType::Look),
		.targetSection = Page<PageType::Look>::Id(),
		.icon = { &st::menuIconPalette },
	});
	AddAbout(builder, Text(
		u"Everything NimboGram adds to Telegram."_q,
		u"Здесь всё, что NimboGram добавляет к Telegram."_q));

	const auto container = builder.container();
	const auto checked = container
		? container->lifetime().make_state<rpl::event_stream<>>()
		: nullptr;
	builder.addButton({
		.id = u"nimbo/plus"_q,
		.title = rpl::single(u"NimboGram Plus"_q),
		.icon = { &st::menuIconPremium },
		.label = checked
			? (checked->events_starting_with({}) | rpl::map([=] {
				return PlusLabel(userId);
			}))
			: rpl::producer<QString>(),
		.onClick = [=] {
			CheckPlus(&controller->session(), true, crl::guard(container, [=] {
				checked->fire({});
				controller->showToast(Tr(
					u"Plus status updated"_q,
					u"Статус Plus обновлён"_q));
			}));
		},
	});
	AddAbout(builder, Text(
		u"Plus is issued by the NimboGram author. "
		"Click the row to check again."_q,
		u"Plus выдаёт автор NimboGram. "
		"Нажмите на строку, чтобы проверить заново."_q));
}

void BuildGhost(SectionBuilder &builder) {
	auto &settings = GetSettings();

	builder.addSkip();
	AddToggle(
		builder,
		u"ghost"_q,
		settings.ghost,
		PageTitleValue(PageType::Ghost));
	builder.addSkip();
	builder.addDivider();
	builder.addSkip();
	AddToggle(builder, u"ghost_read"_q, settings.ghostRead, Text(
		u"Don’t read messages"_q,
		u"Не читать сообщения"_q));
	AddToggle(builder, u"ghost_stories"_q, settings.ghostStories, Text(
		u"Don’t read stories"_q,
		u"Не читать истории"_q));
	AddToggle(builder, u"ghost_online"_q, settings.ghostOnline, Text(
		u"Don’t send “online”"_q,
		u"Не отправлять «онлайн»"_q));
	AddToggle(builder, u"ghost_typing"_q, settings.ghostTyping, Text(
		u"Don’t send “typing”"_q,
		u"Не отправлять «печатает»"_q));
	AddToggle(builder, u"ghost_offline"_q, settings.ghostOffline, Text(
		u"Automatic “offline”"_q,
		u"Автоматический «офлайн»"_q));
	AddAbout(builder, Text(
		u"Choose what to hide. Turn the mode on and off with the switch above "
		"or in the main menu ☰. Telegram’s rules for apps do not allow this "
		"mode.\n\nSecret chats and self-destructing media always report that "
		"they were opened."_q,
		u"Отметьте, что скрывать. Включать и выключать режим можно "
		"переключателем выше или в главном меню ☰. Правила Telegram для "
		"приложений такой режим не разрешают.\n\nСекретные чаты и исчезающие "
		"фото и видео всегда сообщают, что их открыли."_q));
	AddToggle(
		builder,
		u"ghost_read_on_action"_q,
		settings.ghostReadOnAction,
		Text(u"Read on actions"_q, u"Читать при действиях"_q));
	AddAbout(builder, Text(
		u"Reads a chat when you send a message or a reaction to it."_q,
		u"Автоматически читает чат, когда вы отправляете в него сообщение "
		"или ставите реакцию."_q));
	AddToggle(builder, u"ghost_delay"_q, settings.ghostDelay, Text(
		u"Send with a delay"_q,
		u"Использовать отложку"_q));
	AddAbout(builder, Text(
		u"Messages go out as scheduled ones about 12 seconds later, so you "
		"never show online. Better off on a weak connection."_q,
		u"Сообщения уходят как отложенные, примерно через 12 секунд. Так вы "
		"не появляетесь в сети. На слабом интернете лучше не включать."_q));
}

void ExportDatabase(not_null<Window::SessionController*> controller) {
	FileDialog::GetWritePath(
		Core::App().getFileDialogParent(),
		Tr(u"Export database"_q, u"Экспорт базы данных"_q),
		u"NimboGram (*"_q + kDatabaseExtension + ')',
		u"NimboGram-"_q
			+ QDateTime::currentDateTime().toString(u"yyyy-MM-dd-HHmmss"_q)
			+ kDatabaseExtension,
		crl::guard(controller, [=](QString &&path) {
			if (path.isEmpty()) {
				return;
			}
			controller->showToast(ExportKept(&controller->session(), path)
				? Tr(u"Database saved"_q, u"База данных сохранена"_q)
				: Tr(
					u"Could not save the file"_q,
					u"Не удалось сохранить файл"_q));
		}));
}

void ImportDatabase(not_null<Window::SessionController*> controller) {
	FileDialog::GetOpenPath(
		Core::App().getFileDialogParent(),
		Tr(u"Import database"_q, u"Импорт базы данных"_q),
		u"NimboGram (*"_q + kDatabaseExtension + u");;"_q
			+ FileDialog::AllFilesFilter(),
		crl::guard(controller, [=](FileDialog::OpenResult &&result) {
			if (result.paths.isEmpty()) {
				return;
			}
			const auto &path = result.paths.front();
			controller->showToast(ImportKept(&controller->session(), path)
				? Tr(u"Database imported"_q, u"База данных загружена"_q)
				: Tr(
					u"Could not read the file"_q,
					u"Не удалось прочитать файл"_q));
		}));
}

void BuildSpy(SectionBuilder &builder) {
	const auto controller = builder.controller();
	auto &settings = GetSettings();

	builder.addSkip();
	AddToggle(builder, u"keep_deleted"_q, settings.keepDeleted, Text(
		u"Keep deleted messages"_q,
		u"Сохранять удалённые"_q));
	AddToggle(builder, u"keep_edits"_q, settings.keepEdits, Text(
		u"Keep edit history"_q,
		u"Сохранять историю правок"_q));
	AddAbout(builder, Text(
		u"Works for messages this computer has already received. Kept only on "
		"this computer. Secret chats, self-destructing media and "
		"auto-deleting chats are not kept."_q,
		u"Работает для сообщений, которые этот компьютер уже получил. "
		"Хранится только на нём. Секретные чаты, исчезающие фото и видео "
		"и чаты с автоудалением не сохраняются."_q));

	const auto container = builder.container();
	const auto cleared = container
		? container->lifetime().make_state<rpl::event_stream<>>()
		: nullptr;
	AddToggle(builder, u"keep_media"_q, settings.keepMedia, Text(
		u"Keep attachments"_q,
		u"Сохранять вложения"_q));
	builder.addButton({
		.id = u"nimbo/media_folder"_q,
		.title = Text(u"Open folder"_q, u"Открыть папку"_q),
		.st = &st::settingsButtonNoIcon,
		.label = cleared
			? (cleared->events_starting_with({}) | rpl::map([] {
				return Ui::FormatSizeText(KeptMediaSize());
			}))
			: rpl::producer<QString>(),
		.onClick = [] {
			const auto path = KeptMediaFolder();
			QDir().mkpath(path);
			File::Launch(path);
		},
		.keywords = { u"attachments"_q, u"вложения"_q },
	});
	AddAbout(builder, Text(
		u"Copies downloaded files of deleted messages to a separate folder. "
		"Attachments are not removed by themselves."_q,
		u"Копирует уже скачанные файлы удалённых сообщений в отдельную папку. "
		"Вложения сами не удаляются."_q));

	AddToggle(builder, u"read_dates"_q, settings.readDates, Text(
		u"Keep read dates"_q,
		u"Сохранять дату чтения"_q));
	AddAbout(builder, Text(
		u"Remembers when your messages were read. Shown in a message’s "
		"Details."_q,
		u"Запоминает, когда собеседник прочитал ваше сообщение. Видно "
		"в «Подробностях» сообщения."_q));

	AddToggle(builder, u"last_online"_q, settings.lastOnline, Text(
		u"Keep last online"_q,
		u"Сохранять последний онлайн"_q));
	AddAbout(builder, Text(
		u"Remembers when people who hide their last seen were online while "
		"the app is open. The time is approximate and marked with ~."_q,
		u"Запоминает, когда человек со скрытым временем захода был в сети, "
		"пока приложение открыто. Время будет примерным, со знаком ~."_q));

	builder.addButton({
		.id = u"nimbo/export"_q,
		.title = Text(u"Export database"_q, u"Экспорт базы данных"_q),
		.icon = { &st::menuIconExport },
		.onClick = [=] { ExportDatabase(controller); },
	});
	builder.addButton({
		.id = u"nimbo/import"_q,
		.title = Text(u"Import database"_q, u"Импорт базы данных"_q),
		.icon = { &st::menuIconDownload },
		.onClick = [=] { ImportDatabase(controller); },
	});
	AddAbout(builder, Text(
		u"Saves this account’s deleted messages, edit history and read dates "
		"to a file. Import adds them from a file and erases nothing."_q,
		u"Сохраняет удалённые сообщения, историю правок и даты чтения этого "
		"аккаунта в файл. Импорт добавляет их из файла, ничего не стирая."_q));

	builder.addButton({
		.id = u"nimbo/clear"_q,
		.title = Text(u"Clear kept messages"_q, u"Очистить сохранённое"_q),
		.st = &st::settingsAttentionButton,
		.onClick = [=] {
			controller->show(Ui::MakeConfirmBox({
				.text = Tr(
					u"Deleted messages, earlier texts and kept attachments "
					"will be removed from this computer in all accounts. "
					"This cannot be undone."_q,
					u"Удалённые сообщения, прежние тексты и сохранённые "
					"вложения будут стёрты с этого компьютера во всех "
					"аккаунтах. Вернуть их нельзя."_q),
				.confirmed = crl::guard(container, [=](Fn<void()> close) {
					ClearKept();
					cleared->fire({});
					close();
				}),
				.confirmText = tr::lng_box_delete(),
				.confirmStyle = &st::attentionBoxButton,
				.title = Text(
					u"Clear kept messages"_q,
					u"Очистить сохранённое"_q),
			}));
		},
	});
	AddAbout(builder, Text(
		u"Erases all kept deleted messages, edit history, read dates and "
		"attachments from this computer. Ordinary messages stay."_q,
		u"Стирает с этого компьютера все сохранённые удалённые сообщения, "
		"историю правок, даты чтения и вложения. Обычные сообщения "
		"останутся."_q));
}

void BuildLook(SectionBuilder &builder) {
	const auto showOther = builder.showOther();
	auto &settings = GetSettings();

	builder.addSubsectionTitle(Text(
		u"Halo and sky"_q,
		u"Нимб и небо"_q));
	AddToggle(builder, u"halo"_q, settings.halo, Text(
		u"Halo over photos"_q,
		u"Нимб над аватарками"_q));
	AddColors(
		builder,
		u"halo_color"_q,
		settings.haloColor,
		kHaloColors,
		u"Own color of the halo"_q,
		u"Свой цвет нимба"_q,
		[] { return HaloColor(false); });
	AddAbout(builder, Text(
		u"It glows when a person is online, a light runs along it while they "
		"type, and it flashes on a new message. The gray circle returns our "
		"color."_q,
		u"Светится, когда человек в сети. Пока он печатает, по дуге бежит "
		"свет, а на новом сообщении она вспыхивает. Серый кружок возвращает "
		"наш цвет."_q));
	AddToggle(builder, u"sky"_q, settings.sky, Text(
		u"Sky over the chats"_q,
		u"Небо над чатами"_q));
	AddColors(
		builder,
		u"sky_color"_q,
		settings.skyColor,
		kSkyColors,
		u"Own color of the sky"_q,
		u"Свой цвет неба"_q,
		[] {
			const auto now = uint32(GetSettings().skyColor.current());
			return now
				? QColor::fromRgba(now)
				: QColor(0xFF, 0xB0, 0x8A);
		});
	AddAbout(builder, Text(
		u"With the gray circle the sky changes during the day: dawn, day, "
		"sunset and night. Click the sky to turn the ghost mode on."_q,
		u"С серым кружком небо меняется за день: рассвет, день, закат и ночь. "
		"Нажатие на небо включает режим призрака."_q));
	builder.addButton({
		.id = u"nimbo/original_look"_q,
		.title = Text(
			u"Return the look of Telegram"_q,
			u"Вернуть вид Telegram"_q),
		.st = &st::settingsButtonNoIcon,
		.onClick = [] {
			auto &settings = GetSettings();
			settings.halo.set(false);
			settings.sky.set(false);
			settings.haloColor.set(0);
			settings.skyColor.set(0);
		},
	});
	AddAbout(builder, Text(
		u"Turns the halo and the sky off and resets their colors. The green "
		"dot of those who are online comes back."_q,
		u"Выключает нимб и небо и сбрасывает их цвета. Возвращается зелёная "
		"точка у тех, кто в сети."_q));

	AddToggle(builder, u"dark_icon"_q, settings.darkIcon, Text(
		u"Dark app icon"_q,
		u"Тёмная иконка"_q));
	AddAbout(builder, Text(
		u"Changes the icon of the window, the taskbar and the tray. The file "
		"and the pinned shortcut keep the light one."_q,
		u"Меняет иконку окна, на панели задач и в трее. У файла "
		"и закреплённого ярлыка остаётся светлая."_q));

	AddToggle(
		builder,
		u"deleted_translucent"_q,
		settings.deletedTranslucent,
		Text(
			u"See-through deleted messages"_q,
			u"Полупрозрачные удалённые"_q));
	builder.add([](const WidgetContext &ctx) {
		return SectionBuilder::WidgetToAdd{
			.widget = CreateMarkColors(
				ctx.container,
				GetSettings().deletedColor,
				kMarkColors),
		};
	}, [] {
		return SearchEntry{
			.id = u"nimbo/deleted_color"_q,
			.title = Tr(
				u"Color of the deleted mark"_q,
				u"Цвет метки удалённых"_q),
		};
	});
	AddAbout(builder, Text(
		u"Color of the deleted mark. The gray circle uses the theme’s "
		"color."_q,
		u"Цвет метки удалённых сообщений. Серый кружок означает цвет "
		"темы."_q));

	builder.addButton({
		.id = u"nimbo/themes"_q,
		.title = Text(u"Themes"_q, u"Темы"_q),
		.icon = { &st::menuIconPalette },
		.onClick = [=] { showOther(::Settings::ChatId()); },
	});
	AddAbout(builder, Text(
		u"Themes, colors and the chat background are in the chat settings."_q,
		u"Темы, цвета и фон чатов находятся в настройках чатов."_q));

	builder.addSubsectionTitle(Text(
		u"Useful features"_q,
		u"Полезные функции"_q));
	AddToggle(builder, u"local_premium"_q, settings.localPremium, Text(
		u"Local Premium"_q,
		u"Локальный Premium"_q));
	AddAbout(builder, Text(
		u"Turns on the Premium features that work on the computer itself. "
		"Whatever Telegram’s server checks will not work without a real "
		"subscription."_q,
		u"Включает функции Premium, которые работают на самом компьютере. "
		"То, что проверяет сервер Telegram, без настоящей подписки работать "
		"не будет."_q));
	AddToggle(builder, u"hide_ads"_q, settings.hideAds, Text(
		u"Turn off ads"_q,
		u"Отключить рекламу"_q));
	AddAbout(builder, Text(
		u"Hides official Telegram ads in channels, bots, videos, search and "
		"news. Channel owners earn from these ads."_q,
		u"Скрывает официальную рекламу Telegram в каналах, ботах, видео, "
		"поиске и новостях. Владельцы каналов зарабатывают на этой "
		"рекламе."_q));

	builder.addSubsectionTitle(Text(
		u"Hide the extras"_q,
		u"Скрыть лишнее"_q));
	AddToggle(builder, u"hide_premium"_q, settings.hidePremium, Text(
		u"Premium offers"_q,
		u"Предложения Premium"_q));
	AddToggle(builder, u"hide_gifts"_q, settings.hideGifts, Text(
		u"Gift offers"_q,
		u"Предложения подарков"_q));
	AddToggle(builder, u"hide_similar"_q, settings.hideSimilar, Text(
		u"Similar channels"_q,
		u"Похожие каналы"_q));
	AddAbout(builder, Text(
		u"The Premium section and the gifts you received stay available."_q,
		u"Раздел Premium и полученные подарки останутся доступны."_q));
	AddToggle(builder, u"hide_stories"_q, settings.hideStories, Text(
		u"Hide stories"_q,
		u"Скрыть истории"_q));
	AddAbout(builder, Text(
		u"Removes the stories bar and the rings around avatars in lists. "
		"Posting stories is turned off too. Stories in profiles stay."_q,
		u"Убирает ленту историй и кольца вокруг аватарок в списках. "
		"Публикация историй тоже отключается. В профилях истории "
		"останутся."_q));
	AddToggle(
		builder,
		u"hide_settings_rows"_q,
		settings.hideSettingsRows,
		Text(u"Shorten settings"_q, u"Сократить настройки"_q));
	AddAbout(builder, Text(
		u"Hides Stars, Business, Ask a Question and Telegram Features "
		"from the settings list."_q,
		u"Убирает из списка настроек Звёзды, Business, «Задать "
		"вопрос» и «Возможности Telegram»."_q));
}

template <PageType kType>
[[nodiscard]] QString TitleFor() {
	return PageTitle(kType);
}

const auto kRootMeta = BuildHelper({
	.id = Page<PageType::Root>::Id(),
	.parentId = ::Settings::MainId(),
	.title = &tr::lng_menu_settings,
	.icon = &st::menuIconCustomize,
	.customTitle = &TitleFor<PageType::Root>,
}, BuildRoot);

const auto kGhostMeta = BuildHelper({
	.id = Page<PageType::Ghost>::Id(),
	.parentId = Page<PageType::Root>::Id(),
	.title = &tr::lng_menu_settings,
	.icon = &st::menuIconStealth,
	.customTitle = &TitleFor<PageType::Ghost>,
}, BuildGhost);

const auto kSpyMeta = BuildHelper({
	.id = Page<PageType::Spy>::Id(),
	.parentId = Page<PageType::Root>::Id(),
	.title = &tr::lng_menu_settings,
	.icon = &st::menuIconLock,
	.customTitle = &TitleFor<PageType::Spy>,
}, BuildSpy);

const auto kLookMeta = BuildHelper({
	.id = Page<PageType::Look>::Id(),
	.parentId = Page<PageType::Root>::Id(),
	.title = &tr::lng_menu_settings,
	.icon = &st::menuIconPalette,
	.customTitle = &TitleFor<PageType::Look>,
}, BuildLook);

const BuildHelper &PageMeta(PageType type) {
	switch (type) {
	case PageType::Root: return kRootMeta;
	case PageType::Ghost: return kGhostMeta;
	case PageType::Spy: return kSpyMeta;
	case PageType::Look: return kLookMeta;
	}
	Unexpected("Type in Nimbo::PageMeta.");
}

} // namespace

::Settings::Type SettingsId() {
	return Page<PageType::Root>::Id();
}

} // namespace Nimbo
