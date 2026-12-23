// Holt Bilder und Videos, die aus dem Browser aufs Dock gezogen werden.
#pragma once

#include "overlay.hpp"

#include <QByteArray>
#include <QDir>
#include <QImage>
#include <QLockFile>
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

	// root: Ort für den temporären Ordner.
	explicit Downloader(QObject *parent = nullptr, const QString &root = QDir::tempPath());
	~Downloader() override;

	// Adressen aus einem Drag, die beste zuerst: das Bild selbst vor dem
	// Link, in dem es steckt.
	static QStringList candidates(const QMimeData *mime);

	// Erkennt das Format am Dateianfang, denn Endungen und Angaben von
	// Webservern stimmen oft nicht. Liefert die Dateiendung oder nichts.
	static QString detect(const QByteArray &head, MediaKind &kind);

	// Probiert die Adressen der Reihe nach. keep: Dateien, die noch
	// laufen oder warten.
	void start(const QStringList &urls, const QStringList &keep);
	void abort();
	bool isActive() const { return current != nullptr; }

	QString saveImage(const QImage &image, const QStringList &keep);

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
	// Sorgt für einen leeren temporären Ordner. false: Es gibt keinen, dann
	// darf weder geschrieben noch gelöscht werden.
	bool prepareFolder(const QStringList &keep);
	// Räumt auf, was nach einem Absturz von OBS liegen geblieben ist.
	void removeLeftovers();
	QString nextBase();

	const QString root;
	std::unique_ptr<QTemporaryDir> dir; // leer oder gültig
	// Zeigt anderen OBS-Fenstern, dass der Ordner noch benutzt wird. Muss vor
	// dem Ordner freigegeben werden, also hinter ihm stehen.
	std::unique_ptr<QLockFile> lock;
	int counter = 0;
	std::shared_ptr<Job> current;
	std::vector<std::shared_ptr<Job>> jobs;
};
