/*
This file is part of NimboGram, an unofficial client based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nimbo/nimbo_kept.h"

#include "api/api_text_entities.h"
#include "base/crc32hash.h"
#include "base/platform/base_platform_file_utilities.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "core/file_location.h"
#include "data/data_channel.h"
#include "data/data_document.h"
#include "data/data_document_media.h"
#include "data/data_groups.h"
#include "data/data_media_types.h"
#include "data/data_photo.h"
#include "data/data_photo_media.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/history_item_components.h"
#include "lang/lang_keys.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "nimbo/nimbo_settings.h"
#include "settings.h"
#include "ui/layers/generic_box.h"
#include "ui/layers/show.h"
#include "ui/text/format_values.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/popup_menu.h"
#include "window/notifications_manager.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"

#include <QtCore/QDataStream>
#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QSaveFile>
#include <QtCore/QTemporaryDir>

namespace Nimbo {
namespace {

// The file: a mark and then frames [size][crc32][payload], only appended.
// A frame cut by a crash fails the check and is dropped with the next start.
const auto kMark = QByteArray("NIMBOK1\n");
constexpr auto kFrameHeader = int(2 * sizeof(quint32));
constexpr auto kMaxFrame = 16 * 1024 * 1024;
constexpr auto kMaxImport = 1024 * 1024 * 1024;
constexpr auto kMaxNameLength = 80;

enum class RecordType : quint8 {
	Deleted = 1,
	Edit = 2,
	Read = 3,
	Forget = 4,
	ForgetTill = 5,
};

struct Record {
	RecordType type = RecordType::Deleted;
	PeerId peer = 0;
	MsgId id = 0;
	TimeId date = 0;
	QString text; // The earlier text, or the name of the sender.
	QByteArray message;
	QString file;
};

[[nodiscard]] QByteArray Serialize(const Record &record) {
	auto payload = QByteArray();
	{
		auto stream = QDataStream(&payload, QIODevice::WriteOnly);
		stream.setVersion(QDataStream::Qt_5_1);
		stream
			<< quint8(record.type)
			<< quint64(SerializePeerId(record.peer))
			<< qint64(record.id.bare)
			<< qint32(record.date)
			<< record.text
			<< record.message
			<< record.file;
	}
	auto result = QByteArray();
	auto stream = QDataStream(&result, QIODevice::WriteOnly);
	stream
		<< quint32(payload.size())
		<< quint32(base::crc32(payload.constData(), payload.size()));
	stream.writeRawData(payload.constData(), payload.size());
	return result;
}

[[nodiscard]] std::optional<Record> ParsePayload(const QByteArray &payload) {
	auto stream = QDataStream(payload);
	stream.setVersion(QDataStream::Qt_5_1);
	auto type = quint8();
	auto peer = quint64();
	auto id = qint64();
	auto date = qint32();
	auto result = Record();
	stream
		>> type
		>> peer
		>> id
		>> date
		>> result.text
		>> result.message
		>> result.file;
	if (stream.status() != QDataStream::Ok
		|| type < quint8(RecordType::Deleted)
		|| type > quint8(RecordType::ForgetTill)) {
		return {};
	}
	result.type = RecordType(type);
	result.peer = DeserializePeerId(peer);
	result.id = MsgId(id);
	result.date = date;
	return result;
}

struct Parsed {
	std::vector<Record> list;
	int64 goodSize = 0; // Zero when this is not our file.
};

[[nodiscard]] Parsed ParseFile(const QByteArray &data) {
	auto result = Parsed();
	if (!data.startsWith(kMark)) {
		return result;
	}
	auto position = int64(kMark.size());
	while (data.size() - position >= kFrameHeader) {
		auto header = QDataStream(data.mid(position, kFrameHeader));
		auto size = quint32();
		auto hash = quint32();
		header >> size >> hash;
		if (size > kMaxFrame
			|| data.size() - position - kFrameHeader < int64(size)) {
			break;
		}
		const auto payload = data.mid(position + kFrameHeader, size);
		if (quint32(base::crc32(payload.constData(), payload.size()))
			!= hash) {
			break;
		}
		if (auto record = ParsePayload(payload)) {
			result.list.push_back(std::move(*record));
		}
		position += kFrameHeader + size;
	}
	result.goodSize = position;
	return result;
}

[[nodiscard]] QString StoreFolder() {
	return cWorkingDir() + u"tdata/"_q;
}

const auto kStorePrefix = u"nimbo_kept_"_q;

// shortcut: everything is in memory and is read at once with the first use,
// move to an index of the file if archives get over a hundred megabytes.
class Store final {
public:
	explicit Store(const QString &path);

	void attach(not_null<Main::Session*> session);

	// Returns false if there is nothing new in this record.
	bool add(const Record &record);
	void clear();
	[[nodiscard]] bool exportTo(const QString &path) const;
	[[nodiscard]] bool importFrom(const QString &path);

	[[nodiscard]] bool deleted(PeerId peer, MsgId id) const;
	[[nodiscard]] const std::map<MsgId, Record> *deletedIn(
		PeerId peer) const;
	[[nodiscard]] const std::vector<Record> *edits(
		PeerId peer,
		MsgId id) const;
	[[nodiscard]] TimeId readDate(PeerId peer, MsgId id) const;

	// Kept messages that exist in the program now.
	[[nodiscard]] std::vector<not_null<HistoryItem*>> loaded() const;

	void remember(FullMsgId id, const MTPMessage &data);
	[[nodiscard]] const MTPMessage *remembered(FullMsgId id) const;

private:
	bool apply(const Record &record);
	void append(const QByteArray &bytes);
	[[nodiscard]] bool writeAll(const QString &path) const;

	const QString _path;
	QFile _file;
	std::map<PeerId, std::map<MsgId, Record>> _deleted;
	std::map<std::pair<PeerId, MsgId>, std::vector<Record>> _edits;
	std::map<PeerId, std::vector<Record>> _reads;

	base::weak_ptr<Main::Session> _session;
	base::flat_map<FullMsgId, MTPMessage> _remembered;
	rpl::lifetime _lifetime;

};

Store::Store(const QString &path) : _path(path), _file(path) {
	auto file = QFile(_path);
	if (!file.open(QIODevice::ReadOnly) || !file.size()) {
		return;
	}
	const auto data = file.readAll();
	file.close();
	const auto parsed = ParseFile(data);
	if (!parsed.goodSize) {
		LOG(("Nimbo Error: bad archive of kept messages, moved aside."));
		QFile::rename(
			_path,
			_path + u".broken%1"_q.arg(base::unixtime::now()));
		return;
	}
	auto forgotten = false;
	for (const auto &record : parsed.list) {
		apply(record);
		forgotten = forgotten
			|| (record.type == RecordType::Forget)
			|| (record.type == RecordType::ForgetTill);
	}
	if (forgotten || parsed.goodSize != data.size()) {
		// Removed messages should not stay in the file.
		if (!writeAll(_path)) {
			LOG(("Nimbo Error: could not rewrite the archive."));
		}
	}
}

void Store::attach(not_null<Main::Session*> session) {
	if (_session.get() == session) {
		return;
	}
	_session = session;
	_remembered.clear();
	_lifetime.destroy();
	session->data().itemRemoved(
	) | rpl::on_next([=](not_null<const HistoryItem*> item) {
		_remembered.remove(item->fullId());
	}, _lifetime);
	rpl::merge(
		GetSettings().deletedColor.changes() | rpl::to_empty,
		GetSettings().deletedTranslucent.changes() | rpl::to_empty
	) | rpl::on_next([=] {
		for (const auto &item : loaded()) {
			item->history()->owner().requestItemViewRefresh(item);
		}
	}, _lifetime);
}

std::vector<not_null<HistoryItem*>> Store::loaded() const {
	auto result = std::vector<not_null<HistoryItem*>>();
	const auto session = _session.get();
	if (!session) {
		return result;
	}
	for (const auto &[peer, list] : _deleted) {
		for (const auto &[id, record] : list) {
			if (const auto item = session->data().message(peer, id)) {
				result.push_back(item);
			}
		}
	}
	return result;
}

bool Store::apply(const Record &record) {
	switch (record.type) {
	case RecordType::Deleted:
		return _deleted[record.peer].emplace(record.id, record).second;
	case RecordType::Edit: {
		auto &list = _edits[{ record.peer, record.id }];
		if (ranges::any_of(list, [&](const Record &was) {
			return (was.date == record.date) && (was.text == record.text);
		})) {
			return false;
		}
		const auto place = ranges::upper_bound(
			list,
			record.date,
			ranges::less(),
			&Record::date);
		list.insert(place, record);
	} return true;
	case RecordType::Read: {
		auto &list = _reads[record.peer];
		if (ranges::any_of(list, [&](const Record &was) {
			return (was.id >= record.id) && (was.date <= record.date);
		})) {
			return false;
		}
		list.push_back(record);
	} return true;
	case RecordType::Forget: {
		_edits.erase({ record.peer, record.id });
		const auto i = _deleted.find(record.peer);
		if (i != end(_deleted)) {
			i->second.erase(record.id);
		}
	} return true;
	case RecordType::ForgetTill: {
		const auto i = _deleted.find(record.peer);
		if (i != end(_deleted)) {
			i->second.erase(
				begin(i->second),
				i->second.upper_bound(record.id));
		}
		_edits.erase(
			_edits.lower_bound({ record.peer, MsgId() }),
			_edits.upper_bound({ record.peer, record.id }));
	} return true;
	}
	return false;
}

void Store::append(const QByteArray &bytes) {
	if (!_file.isOpen()) {
		QDir().mkpath(QFileInfo(_path).absolutePath());
		if (!_file.open(QIODevice::WriteOnly | QIODevice::Append)) {
			LOG(("Nimbo Error: could not open the archive."));
			return;
		} else if (!_file.size()) {
			_file.write(kMark);
		}
	}
	const auto was = _file.size();
	if (_file.write(bytes) != bytes.size() || !_file.flush()) {
		// Records after a part of a frame would be lost.
		LOG(("Nimbo Error: could not write to the archive."));
		_file.resize(was);
	}
}

bool Store::add(const Record &record) {
	if (!apply(record)) {
		return false;
	}
	append(Serialize(record));
	return true;
}

void Store::clear() {
	_deleted.clear();
	_edits.clear();
	_reads.clear();
	_file.close();
	QFile::remove(_path);
}

bool Store::writeAll(const QString &path) const {
	auto file = QSaveFile(path);
	if (!file.open(QIODevice::WriteOnly)) {
		return false;
	}
	auto good = (file.write(kMark) == kMark.size());
	const auto write = [&](const Record &record) {
		const auto bytes = Serialize(record);
		good = good && (file.write(bytes) == bytes.size());
	};
	for (const auto &[peer, list] : _deleted) {
		for (const auto &[id, record] : list) {
			write(record);
		}
	}
	for (const auto &[key, list] : _edits) {
		ranges::for_each(list, write);
	}
	for (const auto &[peer, list] : _reads) {
		ranges::for_each(list, write);
	}
	return good && file.commit();
}

bool Store::exportTo(const QString &path) const {
	return (QFileInfo(path) != QFileInfo(_path)) && writeAll(path);
}

bool Store::importFrom(const QString &path) {
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxImport) {
		return false;
	}
	const auto parsed = ParseFile(file.readAll());
	if (!parsed.goodSize) {
		return false;
	}
	auto bytes = QByteArray();
	for (auto record : parsed.list) {
		if (record.type == RecordType::Forget
			|| record.type == RecordType::ForgetTill) {
			continue;
		}
		// The copies of attachments stay on the other computer, and a path
		// from a foreign file must not be opened here.
		record.file = QString();
		if (apply(record)) {
			bytes.append(Serialize(record));
		}
	}
	if (!bytes.isEmpty()) {
		append(bytes);
	}
	return true;
}

bool Store::deleted(PeerId peer, MsgId id) const {
	const auto i = _deleted.find(peer);
	return (i != end(_deleted)) && i->second.contains(id);
}

const std::map<MsgId, Record> *Store::deletedIn(PeerId peer) const {
	const auto i = _deleted.find(peer);
	return (i != end(_deleted)) ? &i->second : nullptr;
}

const std::vector<Record> *Store::edits(PeerId peer, MsgId id) const {
	const auto i = _edits.find({ peer, id });
	return (i != end(_edits)) ? &i->second : nullptr;
}

TimeId Store::readDate(PeerId peer, MsgId id) const {
	const auto i = _reads.find(peer);
	auto result = TimeId();
	if (i != end(_reads)) {
		for (const auto &record : i->second) {
			if (record.id >= id && (!result || record.date < result)) {
				result = record.date;
			}
		}
	}
	return result;
}

void Store::remember(FullMsgId id, const MTPMessage &data) {
	_remembered.insert_or_assign(id, data);
}

const MTPMessage *Store::remembered(FullMsgId id) const {
	const auto i = _remembered.find(id);
	return (i != end(_remembered)) ? &i->second : nullptr;
}

[[nodiscard]] auto &Stores() {
	// Never destroyed: messages may be painted while the app is closing.
	static const auto result = new base::flat_map<
		uint64,
		std::unique_ptr<Store>>();
	return *result;
}

[[nodiscard]] not_null<Store*> StoreFor(not_null<Main::Session*> session) {
	auto &store = Stores()[session->uniqueId()];
	if (!store) {
		static const auto check = QCoreApplication::arguments().contains(
			u"-nimbo-kept-check"_q);
		if (check) {
			LOG(("Nimbo: archive check, zero is good: %1"
				).arg(KeptSelfCheck()));
		}
		store = std::make_unique<Store>(StoreFolder()
			+ kStorePrefix
			+ QString::number(session->uniqueId()));
	}
	store->attach(session);
	return store.get();
}

[[nodiscard]] not_null<Store*> StoreFor(not_null<const HistoryItem*> item) {
	return StoreFor(&item->history()->session());
}

[[nodiscard]] bool SelfDestructs(const MTPMessage &message) {
	return message.match([](const MTPDmessage &data) {
		const auto media = data.vmedia();
		return data.vttl_period().value_or_empty()
			|| (media && media->match([](const MTPDmessageMediaPhoto &data) {
				return data.vttl_seconds().value_or_empty() != 0;
			}, [](const MTPDmessageMediaDocument &data) {
				return data.vttl_seconds().value_or_empty() != 0;
			}, [](const auto &) {
				return false;
			}));
	}, [](const auto &) {
		return true;
	});
}

// Self-destructing and auto-deleting messages go away as was chosen.
[[nodiscard]] bool CanKeep(
		not_null<const HistoryItem*> item,
		const MTPMessage *message) {
	const auto media = item->media();
	return item->isRegular()
		&& !item->isService()
		&& !item->isSponsored()
		&& !item->history()->peer->isSelf()
		&& !item->ttlDestroyAt()
		&& !(media && media->ttlSeconds())
		&& !(message && SelfDestructs(*message));
}

// The server answers to a short text of ours only with its id.
[[nodiscard]] std::optional<MTPMessage> OwnTextMessage(
		not_null<const HistoryItem*> item) {
	const auto media = item->media();
	if (!item->out()
		|| item->isPost()
		|| item->originalText().text.isEmpty()
		|| (media && !media->webpage())) {
		return {};
	}
	using Flag = MTPDmessage::Flag;
	const auto &text = item->originalText();
	return MTP_message(
		MTP_flags(Flag::f_out | Flag::f_from_id | Flag::f_entities),
		MTP_int(item->id),
		peerToMTP(item->from()->id),
		MTPint(), // from_boosts_applied
		MTPstring(), // from_rank
		peerToMTP(item->history()->peer->id),
		MTPPeer(), // saved_peer_id
		MTPMessageFwdHeader(),
		MTPlong(), // via_bot_id
		MTPlong(), // via_business_bot_id
		MTPPeer(), // guestchat_via_from
		MTPMessageReplyHeader(),
		MTP_int(item->date()),
		MTP_string(text.text),
		MTP_messageMediaEmpty(),
		MTPReplyMarkup(),
		Api::EntitiesToMTP(&item->history()->session(), text.entities),
		MTPint(), // views
		MTPint(), // forwards
		MTPMessageReplies(),
		MTPint(), // edit_date
		MTPstring(),
		MTPlong(),
		MTPMessageReactions(),
		MTPVector<MTPRestrictionReason>(),
		MTPint(), // ttl_period
		MTPint(), // quick_reply_shortcut_id
		MTPlong(), // effect
		MTPFactCheck(),
		MTPint(), // report_delivery_until_date
		MTPlong(), // paid_message_stars
		MTPSuggestedPost(),
		MTPint(), // schedule_repeat_period
		MTPstring(), // summary_from_language
		MTPRichMessage());
}

[[nodiscard]] QByteArray SerializeMessage(const MTPMessage &message) {
	auto buffer = mtpBuffer();
	message.write(buffer);
	return QByteArray(
		reinterpret_cast<const char*>(buffer.constData()),
		buffer.size() * sizeof(mtpPrime));
}

[[nodiscard]] std::optional<MTPMessage> ParseMessage(
		const QByteArray &bytes) {
	auto buffer = mtpBuffer(bytes.size() / sizeof(mtpPrime));
	memcpy(
		buffer.data(),
		bytes.constData(),
		buffer.size() * sizeof(mtpPrime));
	auto from = buffer.constData();
	auto result = MTPMessage();
	if (!result.read(from, from + buffer.size())
		|| result.type() != mtpc_message) {
		return {};
	}
	return result;
}

// Only what is already on this computer. Photos are shown from the cache,
// so after it is cleared the copy is only in the folder, as on Android.
[[nodiscard]] QString CopyMedia(not_null<HistoryItem*> item) {
	const auto media = item->media();
	const auto photo = media ? media->photo() : nullptr;
	const auto document = media ? media->document() : nullptr;
	const auto folder = KeptMediaFolder();
	if ((!photo && !document) || !QDir().mkpath(folder)) {
		return QString();
	}
	const auto prefix = folder
		+ u"/%1_%2_"_q
			.arg(SerializePeerId(item->history()->peer->id))
			.arg(item->id.bare);
	if (photo) {
		const auto view = photo->activeMediaView();
		const auto path = prefix + u"photo.jpg"_q;
		return (view && view->loaded() && view->saveToFile(path))
			? path
			: QString();
	}
	// The sender chooses this name, it must not lead out of the folder.
	static const auto kBadChars = QRegularExpression(
		u"[\\\\/:*?\"<>|\\x00-\\x1f]"_q);
	const auto name = base::Platform::FileNameFromUserString(
		document->filename().replace(kBadChars, u"_"_q).right(kMaxNameLength));
	const auto path = prefix + (name.isEmpty()
		? (document->isVoiceMessage()
			? u"voice.ogg"_q
			: document->isVideoFile() || document->isVideoMessage()
			? u"video.mp4"_q
			: u"file"_q)
		: name);
	const auto source = document->filepath(true);
	if (!source.isEmpty()) {
		crl::async([=] {
			QFile::copy(source, path);
		});
		return path;
	}
	const auto view = document->activeMediaView();
	const auto bytes = view ? view->bytes() : QByteArray();
	if (bytes.isEmpty()) {
		return QString();
	}
	crl::async([=] {
		auto file = QFile(path);
		if (file.open(QIODevice::WriteOnly)) {
			file.write(bytes);
		}
	});
	return path;
}

[[nodiscard]] bool IsCopyName(const QString &name) {
	static const auto kName = QRegularExpression(u"^\\d+_\\d+_.+"_q);
	return kName.match(name).hasMatch();
}

void EditsBox(
		not_null<Ui::GenericBox*> box,
		const std::vector<Record> &list) {
	box->setTitle(rpl::single(Tr(u"Edit history"_q, u"История правок"_q)));
	box->setWidth(st::boxWideWidth);
	for (const auto &record : list) {
		box->addRow(object_ptr<Ui::FlatLabel>(
			box,
			langDateTimeFull(base::unixtime::parse(record.date)),
			st::boxDividerLabel));
		const auto text = box->addRow(object_ptr<Ui::FlatLabel>(
			box,
			record.text,
			st::boxLabel));
		text->setSelectable(true);
		box->addSkip(st::boxRowPadding.left() / 2);
	}
	box->addButton(tr::lng_close(), [=] { box->closeBox(); });
}

} // namespace

void ClearKept() {
	auto items = std::vector<not_null<HistoryItem*>>();
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (const auto session = account->maybeSession()) {
			const auto list = StoreFor(not_null(session))->loaded();
			items.insert(end(items), begin(list), end(list));
		}
	}
	for (const auto &[id, store] : Stores()) {
		store->clear();
	}
	const auto folder = QDir(StoreFolder());
	for (const auto &name : folder.entryList(
			{ kStorePrefix + '*' },
			QDir::Files)) {
		QFile::remove(folder.absoluteFilePath(name));
	}
	for (const auto &item : items) {
		const auto history = item->history();
		item->destroy();
		if (!history->chatListMessageKnown()) {
			history->requestChatListMessage();
		}
	}
	const auto media = QDir(KeptMediaFolder());
	for (const auto &name : media.entryList(QDir::Files)) {
		if (IsCopyName(name)) {
			QFile::remove(media.absoluteFilePath(name));
		}
	}
}

bool ExportKept(not_null<Main::Session*> session, const QString &path) {
	return StoreFor(session)->exportTo(path);
}

bool ImportKept(not_null<Main::Session*> session, const QString &path) {
	return StoreFor(session)->importFrom(path);
}

QString KeptMediaFolder() {
	return QDir(cWorkingDir()).absoluteFilePath(u"Saved Attachments"_q);
}

int64 KeptMediaSize() {
	auto result = int64();
	auto i = QDirIterator(KeptMediaFolder(), QDir::Files);
	while (i.hasNext()) {
		i.next();
		result += i.fileInfo().size();
	}
	return result;
}

TimeId KeptReadDate(not_null<const HistoryItem*> item) {
	return StoreFor(item)->readDate(item->history()->peer->id, item->id);
}

bool IsKeptDeleted(not_null<const HistoryItem*> item) {
	return IsServerMsgId(item->id)
		&& StoreFor(item)->deleted(item->history()->peer->id, item->id);
}

bool IsKeptDeletedView(not_null<const HistoryItem*> item) {
	if (const auto group = item->history()->owner().groups().find(item)) {
		return ranges::any_of(group->items, IsKeptDeleted);
	}
	return IsKeptDeleted(item);
}

void RememberMessage(not_null<HistoryItem*> item, const MTPMessage &data) {
	if (data.type() == mtpc_message && item->isRegular()) {
		StoreFor(item)->remember(item->fullId(), data);
	}
}

void RememberEdit(not_null<HistoryItem*> item, const MTPMessage &data) {
	if (data.type() != mtpc_message || !item->isRegular()) {
		return;
	}
	const auto store = StoreFor(item);
	const auto was = item->originalText().text;
	if (GetSettings().keepEdits.current()
		&& !was.isEmpty()
		&& was != qs(data.c_message().vmessage())
		&& CanKeep(item, store->remembered(item->fullId()))) {
		const auto edited = item->Get<HistoryMessageEdited>();
		store->add({
			.type = RecordType::Edit,
			.peer = item->history()->peer->id,
			.id = item->id,
			.date = (edited && edited->date) ? edited->date : item->date(),
			.text = was,
		});
	}
	store->remember(item->fullId(), data);
}

void RememberRead(
		not_null<Main::Session*> session,
		PeerId peerId,
		MsgId outboxTillId) {
	if (GetSettings().readDates.current()
		&& IsServerMsgId(outboxTillId)
		&& peerId != session->userPeerId()) {
		StoreFor(session)->add({
			.type = RecordType::Read,
			.peer = peerId,
			.id = outboxTillId,
			.date = base::unixtime::now(),
		});
	}
}

bool KeepDeleted(not_null<HistoryItem*> item) {
	if (IsKeptDeleted(item)) {
		return true;
	} else if (!GetSettings().keepDeleted.current()) {
		return false;
	}
	const auto store = StoreFor(item);
	const auto remembered = store->remembered(item->fullId());
	const auto message = remembered
		? std::make_optional(*remembered)
		: OwnTextMessage(item);
	if (!message || !CanKeep(item, &*message)) {
		return false;
	}
	const auto history = item->history();
	store->add({
		.type = RecordType::Deleted,
		.peer = history->peer->id,
		.id = item->id,
		.date = base::unixtime::now(),
		.text = item->from()->name(),
		.message = SerializeMessage(*message),
		.file = (GetSettings().keepMedia.current()
			? CopyMedia(item)
			: QString()),
	});

	// The part of History::itemVanished for a message that stays.
	if (const auto thread = item->maybeNotificationThread()) {
		thread->removeNotification(item);
	}
	if ((!item->out() || item->isPost())
		&& item->unread(history)
		&& history->unreadCount() > 0) {
		history->setUnreadCount(history->unreadCount() - 1);
	}
	Core::App().notifications().clearFromItem(item);

	const auto owner = &history->owner();
	if (const auto group = owner->groups().find(item)) {
		for (const auto &part : group->items) {
			owner->requestItemViewRefresh(part);
		}
	} else {
		owner->requestItemViewRefresh(item);
	}
	return true;
}

void ForgetKept(not_null<HistoryItem*> item) {
	StoreFor(item)->add({
		.type = RecordType::Forget,
		.peer = item->history()->peer->id,
		.id = item->id,
	});
}

void ForgetKeptTill(not_null<History*> history, MsgId tillId) {
	StoreFor(&history->session())->add({
		.type = RecordType::ForgetTill,
		.peer = history->peer->id,
		.id = tillId,
	});
}

std::vector<not_null<HistoryItem*>> KeptWithoutView(
		not_null<History*> history) {
	auto result = std::vector<not_null<HistoryItem*>>();
	const auto top = history->loadedAtTop();
	const auto bottom = history->loadedAtBottom();
	const auto list = StoreFor(
		&history->session())->deletedIn(history->peer->id);
	if (!list || (history->isEmpty() && !(top && bottom))) {
		return result;
	}
	const auto from = top ? MsgId() : history->minMsgId();
	const auto till = bottom ? ServerMaxMsgId : history->maxMsgId();
	const auto owner = &history->owner();
	const auto finish = list->upper_bound(till);
	for (auto i = list->lower_bound(from); i != finish; ++i) {
		const auto &[id, record] = *i;
		auto item = owner->message(history->peer, id);
		if (!item) {
			const auto message = ParseMessage(record.message);
			if (!message) {
				continue;
			}
			item = history->createItem(id, *message, MessageFlags(), false);

			// Nobody else may bring the sender any more.
			const auto user = item->from()->asUser();
			if (user && !user->isLoaded() && user->name().isEmpty()) {
				user->setName(record.text, QString(), QString(), QString());
			}
			const auto media = item->media();
			const auto document = media ? media->document() : nullptr;
			if (document
				&& !record.file.isEmpty()
				&& document->filepath(true).isEmpty()
				&& QFile::exists(record.file)) {
				document->setLocation(Core::FileLocation(record.file));
			}
		}
		if (!item->mainView()) {
			result.push_back(item);
		}
	}
	return result;
}

void AddEditsAction(
		not_null<Ui::PopupMenu*> menu,
		HistoryItem *item,
		std::shared_ptr<Ui::Show> show) {
	if (!item || !item->isRegular()) {
		return;
	}
	const auto list = StoreFor(not_null<const HistoryItem*>(item))->edits(
		item->history()->peer->id,
		item->id);
	if (list && !list->empty()) {
		menu->addAction(
			Tr(u"Edit history"_q, u"История правок"_q),
			[=, copy = *list] { show->show(Box(EditsBox, copy)); },
			&st::menuIconEdit);
	}
}

int KeptSelfCheck() {
	const auto folder = QTemporaryDir();
	const auto first = folder.filePath(u"first"_q);
	const auto second = folder.filePath(u"second"_q);
	const auto peer = peerFromUser(UserId(7));
	const auto message = Record{
		.type = RecordType::Deleted,
		.peer = peer,
		.id = MsgId(10),
		.date = 100,
		.text = u"Имя"_q,
		.message = QByteArray("\0\1\2\3", 4),
	};
	const auto edit = Record{
		.type = RecordType::Edit,
		.peer = peer,
		.id = MsgId(11),
		.date = 100,
		.text = u"было"_q,
	};
	const auto read = Record{
		.type = RecordType::Read,
		.peer = peer,
		.id = MsgId(20),
		.date = 200,
	};
	{
		auto store = Store(first);
		if (!store.add(message)
			|| !store.add(edit)
			|| !store.add(read)
			|| store.add(edit)) {
			return 1;
		}
	}
	auto file = QFile(first);
	if (!file.open(QIODevice::ReadWrite)) {
		return 2;
	}
	const auto whole = file.size();
	file.seek(whole);
	file.write(Serialize(message).left(15)); // As if a crash cut the frame.
	file.close();
	{
		auto store = Store(first);
		const auto list = store.deletedIn(peer);
		if (QFileInfo(first).size() != whole
			|| !list
			|| list->size() != 1
			|| list->begin()->second.message != message.message
			|| list->begin()->second.text != message.text
			|| !store.edits(peer, MsgId(11))
			|| store.readDate(peer, MsgId(15)) != 200
			|| store.readDate(peer, MsgId(21)) != 0) {
			return 3;
		} else if (!store.exportTo(second)) {
			return 4;
		}
		store.add({
			.type = RecordType::Forget,
			.peer = peer,
			.id = MsgId(10),
		});
	}
	{
		auto store = Store(first);
		if (store.deleted(peer, MsgId(10))
			|| QFileInfo(first).size() >= whole) {
			return 5;
		} else if (!store.importFrom(second)
			|| !store.importFrom(second)
			|| !store.deleted(peer, MsgId(10))
			|| store.edits(peer, MsgId(11))->size() != 1) {
			return 6;
		}
		store.add({
			.type = RecordType::ForgetTill,
			.peer = peer,
			.id = ServerMaxMsgId,
		});
		if (store.deleted(peer, MsgId(10)) || store.edits(peer, MsgId(11))) {
			return 7;
		}
	}
	return Store(first).deleted(peer, MsgId(10)) ? 8 : 0;
}

} // namespace Nimbo
