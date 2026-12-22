/*
This file is part of NimboGram, an unofficial client based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nimbo/nimbo_update.h"

#include "apiwrap.h"
#include "base/openssl_help.h"
#include "base/timer.h"
#include "base/timer_rpl.h"
#include "base/zlib_help.h"
#include "core/application.h"
#include "data/data_channel.h"
#include "data/data_document.h"
#include "data/data_file_origin.h"
#include "data/data_session.h"
#include "main/main_session.h"
#include "nimbo/nimbo_plus.h"
#include "nimbo/nimbo_settings.h"
#include "settings.h"
#include "window/window_session_controller.h"
#include "window/window_session_controller_link_info.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QSaveFile>

#include <openssl/x509.h>

namespace Nimbo {
namespace {

constexpr auto kCheckEvery = 3 * 60 * 60 * crl::time(1000);
constexpr auto kPostsLimit = 20;

// Raise with each public build and put #w<number> in the caption of its zip.
// The same zip updates the program under Wine.
constexpr auto kBuild = 3;
constexpr auto kMaxZip = int64(400) * 1024 * 1024;
constexpr auto kMaxFile = 600 * 1024 * 1024;
constexpr auto kMaxFiles = 16;

// Each zip carries a list of its files signed by the key of the author, so
// a post alone, even a forged one, can't bring a foreign program here.
const auto kPublicKey = QByteArray("MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEIlPG9/2t+9mwkaJv9FgX30UDS1"
	"b/+mPSe3/prmpOiZcUxLMilhYYgc+5frrrgkbb9Fa1KjeZBTowZsndQUdC9w==");

const auto kChannel = u"nimbogram"_q;

enum class Stage {
	None,
	Found,
	Loading,
	Preparing,
	Ready,
};

struct Update {
	rpl::variable<Stage> stage = Stage::None;
	rpl::variable<int> percent = 0;
	int build = 0;
	MsgId postId = 0;
	PeerId peerId = 0;
	DocumentData *document = nullptr;
	base::weak_ptr<Main::Session> session;
	rpl::lifetime loading;
};

[[nodiscard]] Update &Current() {
	// Never destroyed: the application may be already closing.
	static const auto result = new Update();
	return *result;
}

[[nodiscard]] QString ZipPath() {
	return cWorkingDir() + u"tdata/nimbo_update.zip"_q;
}

[[nodiscard]] QString MainFile() {
	return u"NimboGram.exe"_q;
}

[[nodiscard]] QString PlaceOf(const QString &name) {
	return cExeDir() + (name == MainFile() ? cExeName() : name);
}

[[nodiscard]] bool SafeName(const QString &name) {
	return (name == MainFile())
		|| (name.startsWith(u"modules/"_q)
			&& !name.contains(u".."_q)
			&& !name.contains(':')
			&& !name.contains('\\'));
}

[[nodiscard]] bool Signed(
		const QByteArray &data,
		const QByteArray &signature) {
	const auto encoded = QByteArray::fromBase64(kPublicKey);
	auto from = reinterpret_cast<const unsigned char*>(encoded.constData());
	const auto key = d2i_PUBKEY(nullptr, &from, long(encoded.size()));
	const auto context = EVP_MD_CTX_new();
	const auto guard = gsl::finally([&] {
		EVP_MD_CTX_free(context);
		EVP_PKEY_free(key);
		ERR_clear_error();
	});
	return key
		&& context
		&& (EVP_DigestVerifyInit(
			context,
			nullptr,
			EVP_sha256(),
			nullptr,
			key) == 1)
		&& (EVP_DigestVerify(
			context,
			reinterpret_cast<const unsigned char*>(signature.constData()),
			size_t(signature.size()),
			reinterpret_cast<const unsigned char*>(data.constData()),
			size_t(data.size())) == 1);
}

// Not on the main thread. Checks everything and puts the files beside the
// working ones with ".new" added. Returns their names, empty if it failed.
[[nodiscard]] QStringList Prepare(const QString &path, int build) {
	const auto failed = [](const QString &reason) {
		LOG(("Nimbo Error: update refused, %1").arg(reason));
		return QStringList();
	};
	auto file = QFile(path);
	if (file.size() > kMaxZip || !file.open(QIODevice::ReadOnly)) {
		return failed(u"no zip"_q);
	}
	auto zip = zlib::FileToRead(file.readAll());
	const auto read = [&](const QString &name, int limit) {
		return zip.readFileContent(
			(u"NimboGram/"_q + name).toUtf8().constData(),
			zlib::kCaseSensitive,
			limit);
	};
	const auto list = read(u"update.json"_q, 64 * 1024);
	const auto signature = read(u"update.sig"_q, 1024);
	if (zip.error() != UNZ_OK || !Signed(list, signature)) {
		return failed(u"bad signature"_q);
	}
	const auto object = QJsonDocument::fromJson(list).object();
	const auto files = object.value(u"files"_q).toObject();
	if (object.value(u"build"_q).toInt() != build
		|| build <= kBuild
		|| files.size() > kMaxFiles
		|| !files.contains(MainFile())) {
		return failed(u"wrong list"_q);
	}
	auto result = QStringList();
	for (auto i = files.begin(); i != files.end(); ++i) {
		const auto name = i.key();
		if (!SafeName(name)) {
			return failed(u"wrong name"_q);
		}
		const auto content = read(name, kMaxFile);
		const auto hash = QCryptographicHash::hash(
			content,
			QCryptographicHash::Sha256).toHex();
		if (zip.error() != UNZ_OK
			|| hash != i.value().toString().toLatin1()) {
			return failed(u"damaged file "_q + name);
		}
		const auto place = PlaceOf(name);
		QDir().mkpath(QFileInfo(place).absolutePath());
		auto ready = QSaveFile(place + u".new"_q);
		if (!ready.open(QIODevice::WriteOnly)
			|| ready.write(content) != content.size()
			|| !ready.commit()) {
			return failed(u"can't write "_q + name);
		}
		result.push_back(name);
	}
	return result;
}

auto PreparedFiles = QStringList();

// Windows lets a running program be renamed, but not overwritten.
[[nodiscard]] bool Install() {
	auto moved = QStringList();
	const auto rollback = [&] {
		for (const auto &name : moved) {
			const auto place = PlaceOf(name);
			QFile::remove(place);
			QFile::rename(place + u".old"_q, place);
		}
		return false;
	};
	for (const auto &name : PreparedFiles) {
		const auto place = PlaceOf(name);
		QFile::remove(place + u".old"_q);
		if (QFile::exists(place)
			&& !QFile::rename(place, place + u".old"_q)) {
			return rollback();
		}
		moved.push_back(name);
		if (!QFile::rename(place + u".new"_q, place)) {
			return rollback();
		}
	}
	return !PreparedFiles.isEmpty();
}

// What the previous update has left.
void CleanUp() {
	QFile::remove(ZipPath());
	QFile::remove(PlaceOf(MainFile()) + u".old"_q);
	QFile::remove(PlaceOf(MainFile()) + u".new"_q);
	auto i = QDirIterator(
		cExeDir() + u"modules"_q,
		{ u"*.old"_q, u"*.new"_q },
		QDir::Files,
		QDirIterator::Subdirectories);
	while (i.hasNext()) {
		QFile::remove(i.next());
	}
}

void ShowPost(not_null<Window::SessionController*> controller) {
	controller->showPeerByLink(Window::PeerByLinkInfo{
		.usernameOrId = kChannel,
		.messageId = Current().postId,
	});
}

void Fail(base::weak_ptr<Window::SessionController> weak) {
	auto &update = Current();
	update.loading.destroy();
	update.stage = Stage::Found;
	if (const auto controller = weak.get()) {
		controller->showToast(Tr(
			u"The update did not work out, here is the file."_q,
			u"Обновить не получилось, вот пост с файлом."_q));
		ShowPost(controller);
	}
}

void Unpack(base::weak_ptr<Window::SessionController> weak) {
	auto &update = Current();
	update.loading.destroy();
	update.stage = Stage::Preparing;
	crl::async([=, build = update.build] {
		auto files = Prepare(ZipPath(), build);
		crl::on_main([=, files = std::move(files)] {
			QFile::remove(ZipPath());
			if (files.isEmpty()) {
				Fail(weak);
				return;
			}
			PreparedFiles = files;
			Current().stage = Stage::Ready;
		});
	});
}

void Download(not_null<Window::SessionController*> controller) {
	auto &update = Current();
	const auto session = update.session.get();
	const auto document = update.document;
	const auto weak = base::make_weak(controller);
	if (!session || !document) {
		ShowPost(controller);
		return;
	}
	QFile::remove(ZipPath());
	update.percent = 0;
	update.stage = Stage::Loading;
	document->save(FullMsgId(update.peerId, update.postId), ZipPath());
	base::timer_each(
		crl::time(500)
	) | rpl::on_next([=] {
		auto &update = Current();
		if (document->loading()) {
			update.percent = int(document->progress() * 100);
		} else if (QFileInfo(ZipPath()).size() == document->size) {
			Unpack(weak);
		} else {
			Fail(weak);
		}
	}, update.loading);
	session->lifetime().add([] {
		auto &update = Current();
		update.loading.destroy();
		update.document = nullptr;
		if (update.stage.current() == Stage::Loading) {
			update.stage = Stage::Found;
		}
	});
}

[[nodiscard]] bool HasInstaller(const MTPDmessage &data) {
	const auto media = data.vmedia();
	if (!media || media->type() != mtpc_messageMediaDocument) {
		return false;
	}
	const auto document = media->c_messageMediaDocument().vdocument();
	if (!document || document->type() != mtpc_document) {
		return false;
	}
	for (const auto &attribute : document->c_document().vattributes().v) {
		if (attribute.type() == mtpc_documentAttributeFilename) {
			const auto name = qs(
				attribute.c_documentAttributeFilename().vfile_name());
			if (name.endsWith(u".exe"_q, Qt::CaseInsensitive)
				|| name.endsWith(u".zip"_q, Qt::CaseInsensitive)) {
				return true;
			}
		}
	}
	return false;
}

// The newest tagged post decides, as on Android: an older one with
// a bigger number is a recalled version.
void FindUpdate(
		not_null<Main::Session*> session,
		const QVector<MTPMessage> &posts) {
	static const auto kTag = QRegularExpression(u"#w(\\d+)"_q);
	auto &update = Current();
	const auto stage = update.stage.current();
	if (stage != Stage::None && stage != Stage::Found) {
		return;
	}
	for (const auto &post : posts) {
		if (post.type() != mtpc_message) {
			continue;
		}
		const auto &data = post.c_message();
		const auto match = kTag.match(qs(data.vmessage()));
		if (!match.hasMatch() || !HasInstaller(data)) {
			continue;
		}
		auto valid = false;
		const auto build = match.captured(1).toInt(&valid);
		if (!valid) {
			continue;
		} else if (build <= kBuild) {
			break;
		}
		update.build = build;
		update.postId = data.vid().v;
		update.peerId = peerFromMTP(data.vpeer_id());
		update.document = session->data().processDocument(
			*data.vmedia()->c_messageMediaDocument().vdocument());
		update.session = session;
		update.stage = Stage::Found;
		return;
	}
	update.stage = Stage::None;
}

void RequestHistory(
		not_null<Main::Session*> session,
		not_null<ChannelData*> channel,
		int limit,
		Fn<void(const QVector<MTPMessage> &posts)> done,
		Fn<void()> fail) {
	session->api().request(MTPmessages_GetHistory(
		channel->input(),
		MTP_int(0), // offset_id
		MTP_int(0), // offset_date
		MTP_int(0), // add_offset
		MTP_int(limit),
		MTP_int(0), // max_id
		MTP_int(0), // min_id
		MTP_long(0) // hash
	)).done([=](const MTPmessages_Messages &result) {
		result.match([&](const MTPDmessages_messagesNotModified &) {
			fail();
		}, [&](const auto &data) {
			done(data.vmessages().v);
		});
	}).fail(fail).send();
}

} // namespace

void RequestPosts(
		not_null<Main::Session*> session,
		const QString &username,
		int limit,
		Fn<void(const QVector<MTPMessage> &posts)> done,
		Fn<void()> fail) {
	if (const auto peer = session->data().peerByUsername(username)) {
		if (const auto channel = peer->asChannel()) {
			RequestHistory(session, channel, limit, done, fail);
		} else {
			fail();
		}
		return;
	}
	session->api().request(MTPcontacts_ResolveUsername(
		MTP_flags(0),
		MTP_string(username),
		MTP_string()
	)).done([=](const MTPcontacts_ResolvedPeer &result) {
		const auto &data = result.data();
		session->data().processUsers(data.vusers());
		session->data().processChats(data.vchats());
		const auto peer = session->data().peerLoaded(
			peerFromMTP(data.vpeer()));
		if (const auto channel = peer ? peer->asChannel() : nullptr) {
			RequestHistory(session, channel, limit, done, fail);
		} else {
			fail();
		}
	}).fail(fail).send();
}

void CheckChannels(Main::Session *session) {
	static auto Active = base::weak_ptr<Main::Session>();
	static auto LastCheck = crl::time();
	static const auto Check = [] {
		const auto session = Active.get();
		if (!session) {
			return;
		}
		// Marked before the request: an error waits for the next time too.
		LastCheck = crl::now();
		RequestPosts(session, kChannel, kPostsLimit, [=](
				const QVector<MTPMessage> &posts) {
			FindUpdate(session, posts);
		}, [] {});
		CheckPlus(session, true, nullptr);
	};
	// Never destroyed: the application may be already closing.
	static const auto Timer = new base::Timer(Check);

	Active = session;
	if (!session) {
		return;
	}
	[[maybe_unused]] static const auto cleaned = [] {
		CleanUp();
		return true;
	}();
	if (!LastCheck || crl::now() - LastCheck >= kCheckEvery) {
		Check();
	}
	if (!Timer->isActive()) {
		Timer->callEach(kCheckEvery);
	}
}

rpl::producer<QString> UpdateButtonText() {
	return rpl::combine(
		Current().stage.value(),
		Current().percent.value()
	) | rpl::map([](Stage stage, int percent) {
		switch (stage) {
		case Stage::Found:
			return Tr(u"Update NimboGram"_q, u"Обновить NimboGram"_q);
		case Stage::Loading:
			return Tr(u"Downloading: %1%"_q, u"Загрузка: %1%"_q).arg(percent);
		case Stage::Preparing:
			return Tr(u"Preparing..."_q, u"Подготовка..."_q);
		case Stage::Ready:
			return Tr(
				u"Restart and update"_q,
				u"Перезапустить и обновить"_q);
		}
		return QString();
	}) | rpl::distinct_until_changed();
}

void UpdateButtonClicked(not_null<Window::SessionController*> controller) {
	switch (Current().stage.current()) {
	case Stage::Found: Download(controller); break;
	case Stage::Ready:
		if (Install()) {
			Core::Restart();
		} else {
			Fail(base::make_weak(controller));
		}
		break;
	default: break;
	}
}

} // namespace Nimbo
