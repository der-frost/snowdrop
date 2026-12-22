#include "downloader.hpp"

#include <plugin-support.h>
#include <obs-module.h>

#define CURL_DISABLE_DEPRECATION
#include <curl/curl.h>

#include <QDir>
#include <QFile>
#include <QMimeData>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>

#include <cstring>

namespace {
constexpr qint64 MAX_BYTES = 500LL * 1024 * 1024;
constexpr int HEAD_BYTES = 32;

bool isWebAddress(const QString &url)
{
	return url.startsWith("http://", Qt::CaseInsensitive) || url.startsWith("https://", Qt::CaseInsensitive);
}

void add(QStringList &list, QString url)
{
	url = url.trimmed();
	if (url.startsWith("//"))
		url.prepend("https:");
	if ((isWebAddress(url) || url.startsWith("data:image/", Qt::CaseInsensitive)) && !list.contains(url))
		list.append(url);
}

QString displayName(const QString &url)
{
	const QUrl parsed(url);
	const QString file = parsed.fileName();
	if (!file.isEmpty() && file.size() < 80)
		return file;
	return parsed.host();
}
} // namespace

struct Downloader::Transfer {
	Downloader *owner = nullptr;
	Job *job = nullptr;
	QFile file;
	QByteArray head;
	QString extension;
	MediaKind kind = MediaKind::None;
	qint64 written = 0;
	int percent = -2;
	Error error = Error::Network;

	// false bricht die Übertragung ab
	bool take(const char *data, qint64 size)
	{
		if (extension.isEmpty()) {
			head.append(data, size);
			if (head.size() < HEAD_BYTES)
				return true;
			return begin();
		}
		return write(data, size);
	}

	bool begin()
	{
		extension = detect(head, kind);
		if (extension.isEmpty()) {
			error = Error::NotMedia;
			return false;
		}
		return write(head.constData(), head.size());
	}

	bool write(const char *data, qint64 size)
	{
		written += size;
		if (written > MAX_BYTES) {
			error = Error::TooLarge;
			return false;
		}
		return file.write(data, size) == size;
	}

	static size_t onData(char *data, size_t size, size_t count, void *param)
	{
		auto *self = static_cast<Transfer *>(param);
		return self->take(data, (qint64)(size * count)) ? size * count : 0;
	}

	static int onProgress(void *param, curl_off_t total, curl_off_t now, curl_off_t, curl_off_t)
	{
		auto *self = static_cast<Transfer *>(param);
		if (self->job->cancelled)
			return 1;
		if (total > MAX_BYTES) {
			self->error = Error::TooLarge;
			return 1;
		}
		const int percent = total > 0 ? (int)(now * 100 / total) : -1;
		if (percent != self->percent) {
			self->percent = percent;
			Downloader *owner = self->owner;
			Job *job = self->job;
			QMetaObject::invokeMethod(
				owner,
				[owner, job, percent] {
					if (owner->current.get() == job)
						emit owner->progress(percent);
				},
				Qt::QueuedConnection);
		}
		return 0;
	}
};

Downloader::Downloader(QObject *parent) : QObject(parent), dir(QDir::tempPath() + "/snowdrop-XXXXXX") {}

Downloader::~Downloader()
{
	abort();
	reap(true);
}

QStringList Downloader::candidates(const QMimeData *mime)
{
	QStringList list;
	if (!mime)
		return list;

	if (mime->hasHtml()) {
		static const QRegularExpression source(R"(<(?:img|video|source)\b[^>]*?\ssrc\s*=\s*["']([^"']+)["'])",
						       QRegularExpression::CaseInsensitiveOption);
		auto it = source.globalMatch(mime->html());
		while (it.hasNext())
			add(list, it.next().captured(1).replace("&amp;", "&"));
	}

	for (const QUrl &url : mime->urls()) {
		// Google-Bildersuche: Die Adresse des Bildes steckt im Link.
		const QString original = QUrlQuery(url).queryItemValue("imgurl", QUrl::FullyDecoded);
		if (!original.isEmpty())
			list.prepend(original);
		add(list, QString::fromUtf8(url.toEncoded()));
	}

	list.removeIf([](const QString &url) {
		return !isWebAddress(url) && !url.startsWith("data:image/", Qt::CaseInsensitive);
	});

	// Manche Browser liefern nur Text.
	if (list.isEmpty() && mime->hasText() && !mime->text().trimmed().contains(QRegularExpression("\\s")))
		add(list, mime->text());
	return list;
}

QString Downloader::detect(const QByteArray &head, MediaKind &kind)
{
	const auto at = [&head](int pos, const char *text, int size) {
		return head.size() >= pos + size && memcmp(head.constData() + pos, text, (size_t)size) == 0;
	};

	kind = MediaKind::Image;
	if (at(0, "\x89PNG\r\n\x1a\n", 8))
		return "png";
	if (at(0, "\xFF\xD8\xFF", 3))
		return "jpg";
	if (at(0, "GIF8", 4))
		return "gif";
	if (at(0, "RIFF", 4) && at(8, "WEBP", 4))
		return "webp";
	if (at(0, "BM", 2) && at(6, "\0\0\0\0", 4))
		return "bmp";
	if (at(4, "ftypavif", 8))
		return "avif";

	kind = MediaKind::Video;
	if (at(4, "ftyp", 4) && !at(8, "hei", 3) && !at(8, "hev", 3) && !at(8, "mif1", 4) && !at(8, "msf1", 4) &&
	    !at(8, "avi", 3) && !at(8, "M4A", 3))
		return "mp4";
	if (at(0, "\x1A\x45\xDF\xA3", 4))
		return "webm";
	if (at(0, "RIFF", 4) && at(8, "AVI ", 4))
		return "avi";
	if (at(0, "FLV\x01", 4))
		return "flv";

	kind = MediaKind::None;
	return {};
}

void Downloader::start(const QStringList &urls, const QString &keep)
{
	abort();
	reap(false);
	cleanup(keep);

	auto job = std::make_shared<Job>();
	current = job;
	jobs.push_back(job);
	job->thread = std::thread(&Downloader::work, this, job, urls, nextBase());
}

void Downloader::abort()
{
	if (current)
		current->cancelled = true;
	current = nullptr;
}

QString Downloader::saveImage(const QImage &image, const QString &keep)
{
	cleanup(keep);
	const QString path = nextBase() + ".png";
	return image.save(path, "PNG") ? path : QString();
}

// Läuft im eigenen Thread, damit OBS nicht stehen bleibt.
void Downloader::work(std::shared_ptr<Job> job, QStringList urls, QString base)
{
	Error error = Error::Network;
	QString path;
	QString name;
	MediaKind kind = MediaKind::None;

	for (const QString &url : urls) {
		if (job->cancelled)
			break;

		Transfer transfer;
		transfer.owner = this;
		transfer.job = job.get();
		transfer.file.setFileName(base + ".part");
		if (!transfer.file.open(QIODevice::WriteOnly | QIODevice::Truncate))
			break;

		const bool ok = fetch(*job, url, base, transfer);
		transfer.file.close();
		if (ok && !job->cancelled) {
			path = base + "." + transfer.extension;
			if (QFile::rename(base + ".part", path)) {
				kind = transfer.kind;
				name = url.startsWith("data:", Qt::CaseInsensitive)
					       ? QString::fromUtf8(obs_module_text("Browser.Image"))
					       : displayName(url);
				break;
			}
			path.clear();
		}
		// Die erste Adresse ist die eigentlich gemeinte.
		if (url == urls.first())
			error = transfer.error;
	}
	QFile::remove(base + ".part");

	QMetaObject::invokeMethod(
		this,
		[this, job, path, name, kind, error] {
			if (current != job)
				return;
			current = nullptr;
			if (path.isEmpty())
				emit failed(error);
			else
				emit finished(path, kind, name);
		},
		Qt::QueuedConnection);
	job->done = true;
}

bool Downloader::fetch(Job &job, const QString &url, const QString &, Transfer &transfer)
{
	if (url.startsWith("data:", Qt::CaseInsensitive)) {
		const int comma = (int)url.indexOf(',');
		if (comma < 0 || !url.left(comma).endsWith(";base64", Qt::CaseInsensitive)) {
			transfer.error = Error::NotMedia;
			return false;
		}
		const QByteArray encoded = QByteArray::fromPercentEncoding(url.mid(comma + 1).toLatin1());
		const QByteArray data = QByteArray::fromBase64(encoded);
		return transfer.take(data.constData(), data.size()) && !transfer.extension.isEmpty();
	}

	CURL *curl = curl_easy_init();
	if (!curl)
		return false;

	const QByteArray address = url.toUtf8();
	curl_slist *headers = curl_slist_append(
		nullptr, "Accept: image/png,image/jpeg,image/gif,image/webp,video/mp4,video/webm,*/*;q=0.5");

	curl_easy_setopt(curl, CURLOPT_URL, address.constData());
	curl_easy_setopt(curl, CURLOPT_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
	curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS, (long)(CURLPROTO_HTTP | CURLPROTO_HTTPS));
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 10L);
	curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
	curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
	curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 20L);
	curl_easy_setopt(curl, CURLOPT_USERAGENT, "Mozilla/5.0 (compatible; OBS plugin)");
	curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, Transfer::onData);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &transfer);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, Transfer::onProgress);
	curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &transfer);
#ifdef _WIN32
	// Wie OBS selbst: Zertifikate prüfen, aber nicht scheitern, wenn die
	// Sperrliste gerade nicht erreichbar ist.
	curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, (long)CURLSSLOPT_REVOKE_BEST_EFFORT);
#endif

	CURLcode code = curl_easy_perform(curl);
	// Dateien, die kürzer sind als der geprüfte Anfang
	if (code == CURLE_OK && transfer.extension.isEmpty() && !transfer.begin())
		code = CURLE_WRITE_ERROR;

	if (code != CURLE_OK && !job.cancelled && transfer.error == Error::Network)
		obs_log(LOG_WARNING, "download failed: %s", curl_easy_strerror(code));

	curl_slist_free_all(headers);
	curl_easy_cleanup(curl);
	return code == CURLE_OK;
}

// Abgebrochene Downloads dürfen im Hintergrund auslaufen, sonst würde das
// Fenster beim Abbrechen kurz hängen.
void Downloader::reap(bool wait)
{
	for (auto it = jobs.begin(); it != jobs.end();) {
		if (wait || (*it)->done) {
			if ((*it)->thread.joinable())
				(*it)->thread.join();
			it = jobs.erase(it);
		} else {
			++it;
		}
	}
}

void Downloader::cleanup(const QString &keep)
{
	const QDir folder(dir.path());
	for (const QString &file : folder.entryList(QDir::Files)) {
		const QString path = folder.filePath(file);
		if (path != keep && !file.endsWith(".part"))
			QFile::remove(path);
	}
}

QString Downloader::nextBase()
{
	return dir.filePath(QString::number(++counter));
}
