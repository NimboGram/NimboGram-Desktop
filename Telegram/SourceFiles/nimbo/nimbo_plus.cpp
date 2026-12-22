/*
This file is part of NimboGram, an unofficial client based on Telegram Desktop.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "nimbo/nimbo_plus.h"

#include "base/openssl_help.h"
#include "base/unixtime.h"
#include "main/main_session.h"
#include "nimbo/nimbo_update.h"
#include "settings.h"

#include <QtCore/QFile>
#include <QtCore/QSaveFile>
#include <QtCore/QtEndian>

#include <openssl/x509.h>

namespace Nimbo {
namespace {

// The program that issues Plus posts a signed list to the channel:
// NIMBOPLUS:<payload b64url>.<ECDSA P-256 SHA-256 signature b64url>,
// payload = version(1) + issued(uint32) + N * (hash(8) + until(uint32)),
// hash = the first 8 bytes of sha256("nimbo-plus:" + user id).
constexpr auto kCheckEvery = 3 * 60 * 60 * crl::time(1000);
constexpr auto kPostsLimit = 5;
constexpr auto kVersion = 1;
constexpr auto kHeaderSize = 5;
constexpr auto kEntrySize = 12;
constexpr auto kMaxTextSize = 64 * 1024;

const auto kChannel = u"nimbogram_service"_q;
const auto kPrefix = QByteArray("NIMBOPLUS:");
const auto kPublicKey = QByteArray("MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEPuCVxJ8jIbBl94QU"
	"tVxpJj7UOOYKBN9vISRb7EzwdBAbTvMZoZ7OyC4xUdE+838fvM8GtN8rXH8k8HGHz49X"
	"IA==");

struct List {
	uint32 issued = 0;
	base::flat_map<uint64, uint32> entries;
};

struct State {
	List list;
	base::weak_ptr<Main::Session> checking;
	crl::time lastCheck = 0;
};

[[nodiscard]] QString ListPath() {
	return cWorkingDir() + u"tdata/nimbo_plus"_q;
}

[[nodiscard]] bool SignatureValid(
		const QByteArray &payload,
		const QByteArray &signature) {
	const auto encoded = QByteArray::fromBase64(kPublicKey);
	auto data = reinterpret_cast<const unsigned char*>(encoded.constData());
	const auto key = d2i_PUBKEY(nullptr, &data, long(encoded.size()));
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
			reinterpret_cast<const unsigned char*>(payload.constData()),
			size_t(payload.size())) == 1);
}

[[nodiscard]] std::optional<List> Parse(const QByteArray &text) {
	if (text.size() > kMaxTextSize || !text.startsWith(kPrefix)) {
		return {};
	}
	const auto parts = text.mid(kPrefix.size()).trimmed().split('.');
	if (parts.size() != 2) {
		return {};
	}
	const auto options = QByteArray::Base64UrlEncoding
		| QByteArray::AbortOnBase64DecodingErrors;
	const auto payload = QByteArray::fromBase64Encoding(parts[0], options);
	const auto signature = QByteArray::fromBase64Encoding(parts[1], options);
	if (!payload
		|| !signature
		|| payload.decoded.size() < kHeaderSize
		|| (payload.decoded.size() - kHeaderSize) % kEntrySize != 0
		|| payload.decoded.at(0) != kVersion
		|| !SignatureValid(payload.decoded, signature.decoded)) {
		return {};
	}
	const auto from = payload.decoded.constData();
	auto result = List{ .issued = qFromBigEndian<uint32>(from + 1) };
	const auto till = payload.decoded.size();
	for (auto i = qsizetype(kHeaderSize); i != till; i += kEntrySize) {
		result.entries[qFromBigEndian<uint64>(from + i)]
			= qFromBigEndian<uint32>(from + i + sizeof(uint64));
	}
	return result;
}

// The stored list is the signed text itself and is verified on each start,
// so editing the file gives nothing.
[[nodiscard]] State &GetState() {
	static auto result = [] {
		auto state = State();
		auto file = QFile(ListPath());
		if (file.open(QIODevice::ReadOnly)) {
			if (auto list = Parse(file.read(kMaxTextSize))) {
				state.list = std::move(*list);
			}
		}
		return state;
	}();
	return result;
}

void Accept(const QByteArray &text) {
	auto list = Parse(text);
	auto &state = GetState();
	if (!list || list->issued <= state.list.issued) {
		return;
	}
	state.list = std::move(*list);
	auto file = QSaveFile(ListPath());
	if (!file.open(QIODevice::WriteOnly)
		|| file.write(text) != text.size()
		|| !file.commit()) {
		LOG(("Nimbo Error: could not save the Plus list."));
	}
}

[[nodiscard]] uint64 HashKey(UserId userId) {
	const auto text = "nimbo-plus:" + QByteArray::number(
		qulonglong(userId.bare));
	const auto hash = openssl::Sha256(bytes::make_span(text));
	return qFromBigEndian<uint64>(hash.data());
}

} // namespace

int PlusUntil(UserId userId) {
	const auto &entries = GetState().list.entries;
	const auto i = entries.find(HashKey(userId));
	return (i == end(entries))
		? kPlusNone
		: int(std::min(i->second, uint32(std::numeric_limits<int>::max())));
}

bool HasPlus(UserId userId) {
	const auto until = PlusUntil(userId);
	return (until == kPlusForever) || (until > base::unixtime::now());
}

void CheckPlus(
		not_null<Main::Session*> session,
		bool force,
		Fn<void()> done) {
	auto &state = GetState();
	if (state.checking
		|| (!force
			&& state.lastCheck
			&& crl::now() - state.lastCheck < kCheckEvery)) {
		return;
	}
	state.checking = session;
	state.lastCheck = crl::now();
	RequestPosts(session, kChannel, kPostsLimit, [=](
			const QVector<MTPMessage> &posts) {
		GetState().checking = nullptr;
		for (const auto &post : posts) {
			if (post.type() == mtpc_message) {
				Accept(post.c_message().vmessage().v);
			}
		}
		if (done) {
			done();
		}
	}, [] {
		GetState().checking = nullptr;
	});
}

} // namespace Nimbo
