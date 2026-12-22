#include "update-check.hpp"
#include "http.hpp"

#include <obs-module.h>
#include <plugin-support.h>

#include <QJsonDocument>
#include <QJsonObject>
#include <QVersionNumber>

namespace {
constexpr size_t MAX_ANSWER = 1024 * 1024;

size_t onData(char *data, size_t size, size_t count, void *param)
{
	auto *answer = static_cast<QByteArray *>(param);
	const size_t bytes = size * count;
	if ((size_t)answer->size() + bytes > MAX_ANSWER)
		return 0;
	answer->append(data, (qsizetype)bytes);
	return bytes;
}

int onProgress(void *param, curl_off_t, curl_off_t, curl_off_t, curl_off_t)
{
	return static_cast<std::atomic<bool> *>(param)->load() ? 1 : 0;
}
} // namespace

UpdateCheck::UpdateCheck(QObject *parent) : QObject(parent) {}

UpdateCheck::~UpdateCheck()
{
	stop();
}

void UpdateCheck::start(const QString &address, const QString &current)
{
	stop();
	cancelled = false;
	thread = std::thread(&UpdateCheck::work, this, address.toUtf8(), current);
}

void UpdateCheck::stop()
{
	cancelled = true;
	if (thread.joinable())
		thread.join();
}

QString UpdateCheck::newer(const QByteArray &answer, const QString &current)
{
	QString tag = QJsonDocument::fromJson(answer).object().value("tag_name").toString();
	if (tag.startsWith('v'))
		tag.remove(0, 1);

	// Nur die Zahlen übernehmen, nie fremden Text anzeigen.
	const QVersionNumber latest = QVersionNumber::fromString(tag);
	if (latest.isNull() || latest <= QVersionNumber::fromString(current))
		return {};
	return latest.toString();
}

void UpdateCheck::work(QByteArray address, QString current)
{
	CURL *curl = curl_easy_init();
	if (!curl)
		return;

	QByteArray answer;
	setupRequest(curl, address.constData());
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, onData);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &answer);
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
	curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, onProgress);
	curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &cancelled);
	const CURLcode code = curl_easy_perform(curl);
	curl_easy_cleanup(curl);

	if (cancelled)
		return;
	if (code != CURLE_OK) {
		obs_log(LOG_INFO, "update check failed: %s", curl_easy_strerror(code));
		return;
	}

	const QString version = newer(answer, current);
	if (version.isEmpty())
		return;

	obs_log(LOG_INFO, "new version available: %s", version.toUtf8().constData());
	QMetaObject::invokeMethod(
		this,
		[this, version] {
			if (!cancelled)
				emit available(version);
		},
		Qt::QueuedConnection);
}
