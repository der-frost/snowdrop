// Holt Bilder und Videos, die aus dem Browser aufs Dock gezogen werden.
#pragma once

#include "overlay.hpp"

#include <QByteArray>
#include <QImage>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

class QMimeData;

class Downloader : public QObject {
	Q_OBJECT

public:
	enum class Error {
		Network,  // nicht erreichbar oder abgelehnt
		NotMedia, // Webseite oder unbekanntes Format
		TooLarge,
	};

	explicit Downloader(QObject *parent = nullptr);
	~Downloader() override;

	// Adressen aus einem Drag, die beste zuerst: das Bild selbst vor dem
	// Link, in dem es steckt.
	static QStringList candidates(const QMimeData *mime);

	// Erkennt das Format am Dateianfang, denn Endungen und Angaben von
	// Webservern stimmen oft nicht. Liefert die Dateiendung oder nichts.
	static QString detect(const QByteArray &head, MediaKind &kind);

	// Probiert die Adressen der Reihe nach. keep: Datei, die noch läuft.
	void start(const QStringList &urls, const QString &keep);
	void abort();
	bool isActive() const { return current != nullptr; }

	QString saveImage(const QImage &image, const QString &keep);

signals:
	void progress(int percent); // -1: Größe unbekannt
	void finished(const QString &path, MediaKind kind, const QString &name);
	void failed(Downloader::Error error);

private:
	struct Job {
		std::atomic<bool> cancelled{false};
		std::atomic<bool> done{false};
		std::thread thread;
	};
	struct Transfer;

	void work(std::shared_ptr<Job> job, QStringList urls, QString base);
	bool fetch(Job &job, const QString &url, const QString &base, Transfer &transfer);
	void reap(bool wait);
	void cleanup(const QString &keep);
	QString nextBase();

	QTemporaryDir dir;
	int counter = 0;
	std::shared_ptr<Job> current;
	std::vector<std::shared_ptr<Job>> jobs;
};
