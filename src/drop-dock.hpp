#pragma once

#include "downloader.hpp"
#include "overlay.hpp"
#include "settings.hpp"
#include "update-check.hpp"

#include <QPixmap>
#include <QString>
#include <QWidget>

class QAction;
class QMimeData;
class QPushButton;
class QTimer;

// Die eigentliche Ablagefläche.
class DropArea : public QWidget {
	Q_OBJECT

public:
	enum class State { Empty, Ready, Live };

	explicit DropArea(QWidget *parent = nullptr);

	void setContent(State state, const QString &name, const QPixmap &preview);
	void setMessage(const QString &message);
	const QString &currentMessage() const { return message; }

	QSize sizeHint() const override { return {240, 160}; }

signals:
	void fileDropped(const QString &path);
	void addressesDropped(const QStringList &urls);
	void imageDropped(const QImage &image);
	void clicked();

protected:
	void paintEvent(QPaintEvent *event) override;
	void dragEnterEvent(QDragEnterEvent *event) override;
	void dragMoveEvent(QDragMoveEvent *event) override;
	void dragLeaveEvent(QDragLeaveEvent *event) override;
	void dropEvent(QDropEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseReleaseEvent(QMouseEvent *event) override;

private:
	State state = State::Empty;
	QString name;
	QString message;
	QPixmap preview;
	bool hovering = false;
	bool pressed = false;
};

class DropDock : public QWidget {
	Q_OBJECT

public:
	explicit DropDock(QWidget *parent = nullptr);
	~DropDock() override;

	static MediaKind kindOf(const QString &path);
	static QString firstSupportedFile(const QMimeData *mime);
	static bool isSupported(const QMimeData *mime);

	// Nimmt alles vom Stream, z. B. beim Beenden von OBS.
	void clear();

	DropArea *dropArea() const { return area; }
	const Overlay &currentOverlay() const { return overlay; }
	bool isLoading() const { return downloader->isActive(); }

private:
	void openFile(const QString &path);
	void openAddresses(const QStringList &urls);
	void openImage(const QImage &image);
	void open(const QString &path, MediaKind kind, const QString &name);
	void onProgress(int percent);
	void onDownloadFailed(Downloader::Error error);
	void onClick();
	void goLive();
	void unload();
	void refresh();
	void checkPicture();
	void editPosition();
	void editVolume();
	void updateVolumeText();
	void checkForUpdates();
	void showUpdate(const QString &version);
	void buildMenu(class QMenu *menu);

	Settings settings;
	Overlay overlay;
	DropArea *area;
	QTimer *pictureCheck;
	QAction *volumeAction = nullptr;
	Downloader *downloader;
	UpdateCheck *updates;
	QPushButton *updateButton;
	QString filePath;
	QString fileName;
	QPixmap preview;
};
