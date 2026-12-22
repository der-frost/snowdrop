// Fragt GitHub nach der neuesten Version. Lädt nichts herunter und
// installiert nichts, es gibt nur einen Hinweis.
#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

#include <atomic>
#include <thread>

class UpdateCheck : public QObject {
	Q_OBJECT

public:
	static constexpr const char *API = "https://api.github.com/repos/der-frost/snowdrop/releases/latest";
	static constexpr const char *PAGE = "https://github.com/der-frost/snowdrop/releases/latest";

	explicit UpdateCheck(QObject *parent = nullptr);
	~UpdateCheck() override;

	// Läuft im Hintergrund. Ohne Netz passiert einfach nichts.
	void start(const QString &address, const QString &current);
	void stop();

	// Versionsnummer aus der Antwort, wenn sie neuer ist als current.
	static QString newer(const QByteArray &answer, const QString &current);

signals:
	void available(const QString &version);

private:
	void work(QByteArray address, QString current);

	std::atomic<bool> cancelled{false};
	std::thread thread;
};
