#include "downloader.hpp"
#include "http.hpp"

#include <plugin-support.h>
#include <obs-module.h>

#include <QFile>
#include <QFileInfo>
#include <QMimeData>
#include <QRegularExpression>
#include <QUrl>
#include <QUrlQuery>

#include <cstring>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace {
constexpr qint64 MAX_BYTES = 500LL * 1024 * 1024;
// In Webseiten eingebettete Bilder, als Text in Base64: etwa 50 MB
constexpr qsizetype MAX_EMBEDDED_CHARS = 70 * 1024 * 1024;
constexpr int HEAD_BYTES = 32;
// Eine Webseite könnte Tausende Adressen unterschieben.
constexpr int MAX_ADDRESSES = 10;
constexpr const char *FOLDER_NAME = "snowdrop-";
constexpr const char *LOCK_NAME = "snowdrop.lock";

// Nur Dateien mit solchen Namen legt der Downloader an, nur die löscht er.
bool isOwnFile(const QString &name)
{
	static const QRegularExpression pattern("^[0-9]+\\.[a-z0-9]+$");
	return pattern.match(name).hasMatch();
}

bool isWebAddress(const QString &url)
{
	return url.startsWith("http://", Qt::CaseInsensitive) || url.startsWith("https://", Qt::CaseInsensitive);
}

void add(QStringList &list, QString url)
{
	url = url.trimmed();
	if (url.startsWith("//"))
		url.prepend("https:");
	url.replace(' ', "%20");
	if ((isWebAddress(url) || url.startsWith("data:image/", Qt::CaseInsensitive)) && !list.contains(url))
		list.append(url);
}

// Setzt pos hinter den Namen des nächsten Tags mit einem Bild oder Video. Hier
// und in takeSource wird jedes Zeichen nur einmal gelesen: Suchausdrücke
// brauchen bei bösartigem HTML zu lange.
bool findTag(const QString &html, qsizetype &pos)
{
	while ((pos = html.indexOf('<', pos)) >= 0) {
		pos++;
		for (const char *name : {"img", "video", "source"}) {
			const qsizetype end = pos + (qsizetype)strlen(name);
			if (end < html.size() && html.at(end).isSpace() &&
			    QStringView(html).mid(pos, end - pos).compare(QLatin1String(name), Qt::CaseInsensitive) == 0) {
				pos = end;
				return true;
			}
		}
	}
	return false;
}

// Liefert src="…" des Tags, in dem pos steht, und setzt pos dahinter.
QString takeSource(const QString &html, qsizetype &pos)
{
	const auto skipSpaces = [&html](qsizetype i) {
		while (i < html.size() && html.at(i).isSpace())
			i++;
		return i;
	};

	while (pos < html.size() && html.at(pos) != '>') {
		const QChar c = html.at(pos++);
		if (c == '"' || c == '\'') {
			// Werte überspringen, darin darf auch > stehen.
			const qsizetype end = html.indexOf(c, pos);
			pos = end < 0 ? html.size() : end + 1;
		} else if (c.isSpace() && QStringView(html).mid(pos, 3).compare(QLatin1String("src"), Qt::CaseInsensitive) == 0) {
			pos = skipSpaces(pos + 3);
			if (pos >= html.size() || html.at(pos) != '=')
				continue;
			pos = skipSpaces(pos + 1);
			if (pos >= html.size() || (html.at(pos) != '"' && html.at(pos) != '\''))
				continue;
			const qsizetype begin = pos + 1;
			const qsizetype end = html.indexOf(html.at(pos), begin);
			pos = end < 0 ? html.size() : end + 1;
			return end < 0 ? QString() : html.mid(begin, end - begin);
		}
	}
	return {};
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

Downloader::Downloader(QObject *parent, const QString &root_) : QObject(parent), root(root_) {}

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
		const QString html = mime->html();
		qsizetype pos = 0;
		while (list.size() < MAX_ADDRESSES && findTag(html, pos))
			add(list, takeSource(html, pos).replace("&amp;", "&"));
	}

	for (const QUrl &url : mime->urls().mid(0, MAX_ADDRESSES)) {
		// Google-Bildersuche: Die Adresse des Bildes steckt im Link.
		QStringList original;
		add(original, QUrlQuery(url).queryItemValue("imgurl", QUrl::FullyDecoded));
		list = original + list;
		add(list, QString::fromUtf8(url.toEncoded()));
	}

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

	// Abspiellisten sind Text und könnten sich mit einem falschen Anfang
	// tarnen, um auf andere Dateien zu verweisen. Echte Bilder haben immer ein
	// Nullbyte am Anfang, dort hört FFmpeg auf, nach Text zu suchen.
	const bool binary = head.left(HEAD_BYTES).contains('\0');

	kind = binary ? MediaKind::Image : MediaKind::None;
	if (binary) {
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
		if (at(0, "\0", 1) && at(4, "ftypavif", 8))
			return "avif";
	}

	kind = MediaKind::Video;
	if (at(0, "\0", 1) && at(4, "ftyp", 4) && !at(8, "hei", 3) && !at(8, "hev", 3) && !at(8, "mif1", 4) && !at(8, "msf1", 4) &&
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

void Downloader::start(const QStringList &urls, const QStringList &keep)
{
	abort();
	reap(false);
	const QString base = prepareFolder(keep) ? nextBase() : QString();

	auto job = std::make_shared<Job>();
	current = job;
	jobs.push_back(job);
	job->thread = std::thread(&Downloader::work, this, job, urls, base);
}

void Downloader::abort()
{
	if (current)
		current->cancelled = true;
	current = nullptr;
}

QString Downloader::saveImage(const QImage &image, const QStringList &keep)
{
	if (!prepareFolder(keep))
		return {};
	QFile file(nextBase() + ".png");
	// flush: Eine volle Platte fällt sonst erst beim Schließen auf.
	if (file.open(QIODevice::WriteOnly) && image.save(&file, "PNG") && file.flush())
		return file.fileName();
	file.close();
	file.remove();
	return {};
}

// Läuft im eigenen Thread, damit OBS nicht stehen bleibt. Ohne base gibt es
// keinen Ordner zum Speichern, dann kommt nur die Fehlermeldung.
void Downloader::work(std::shared_ptr<Job> job, QStringList urls, QString base)
{
	Error error = Error::Network;
	QString path;
	QString name;
	MediaKind kind = MediaKind::None;

	for (const QString &url : urls) {
		if (job->cancelled || base.isEmpty())
			break;

		Transfer transfer;
		transfer.owner = this;
		transfer.job = job.get();
		transfer.file.setFileName(base + ".part");
		if (!transfer.file.open(QIODevice::WriteOnly | QIODevice::Truncate))
			break;

		const bool ok = fetch(*job, url, base, transfer);
		// Eine volle Platte fällt manchmal erst hier auf.
		const bool saved = transfer.file.flush() && transfer.file.size() == transfer.written;
		transfer.file.close();
		if (ok && saved && !job->cancelled) {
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
	if (!base.isEmpty())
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
		// Vor dem Umwandeln prüfen, denn das braucht ein Vielfaches an Speicher.
		if (url.size() > MAX_EMBEDDED_CHARS)
			return false;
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

	setupRequest(curl, address.constData());
	curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, Transfer::onData);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &transfer);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, Transfer::onProgress);
	curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &transfer);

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

void Downloader::removeLeftovers()
{
	const QDir parent(root);
	const auto folders = parent.entryInfoList({QString(FOLDER_NAME) + "*"}, QDir::Dirs | QDir::NoSymLinks);
	for (const QFileInfo &info : folders) {
		const QDir folder(info.filePath());
		if (!folder.exists(LOCK_NAME))
			continue;
#ifndef _WIN32
		// Den Ordner für temporäre Dateien teilen sich dort alle Benutzer.
		if (info.ownerId() != geteuid())
			continue;
#endif
		// Klappt nur, wenn das OBS, dem der Ordner gehört, nicht mehr läuft.
		QLockFile old(folder.filePath(LOCK_NAME));
		old.setStaleLockTime(0);
		if (!old.tryLock(0))
			continue;
		for (const QString &file : folder.entryList(QDir::Files)) {
			if (isOwnFile(file))
				QFile::remove(folder.filePath(file));
		}
		old.unlock();
		// Entfernt nur einen leeren Ordner. Fremde Dateien bleiben liegen.
		parent.rmdir(info.fileName());
	}
}

bool Downloader::prepareFolder(const QStringList &keep)
{
	// Aufräumprogramme löschen den Ordner manchmal, während OBS läuft.
	if (!dir || !QDir(dir->path()).exists()) {
		lock.reset();
		if (dir)
			dir->setAutoRemove(false);
		else
			removeLeftovers();
		dir = std::make_unique<QTemporaryDir>(root + "/" + FOLDER_NAME + "XXXXXX");
		if (!dir->isValid()) {
			obs_log(LOG_WARNING, "no temporary folder: %s", dir->errorString().toUtf8().constData());
			dir.reset();
			return false;
		}
		lock = std::make_unique<QLockFile>(dir->filePath(LOCK_NAME));
		lock->setStaleLockTime(0);
		lock->tryLock(0);
	}

	// Ein leerer Pfad wäre der Arbeitsordner von OBS, dort nie löschen.
	const QString path = dir->path();
	if (path.isEmpty())
		return false;

	const QDir folder(path);
	for (const QString &file : folder.entryList(QDir::Files)) {
		const QString old = folder.filePath(file);
		if (isOwnFile(file) && !file.endsWith(".part") && !keep.contains(old))
			QFile::remove(old);
	}
	return true;
}

QString Downloader::nextBase()
{
	return dir->filePath(QString::number(++counter));
}
