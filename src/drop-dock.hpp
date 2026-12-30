#pragma once

#include "downloader.hpp"
#include "overlay.hpp"
#include "settings.hpp"
#include "update-check.hpp"
#include "video-preview.hpp"

#include <QPixmap>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <memory>
#include <vector>

class QAction;
class QMimeData;
class QPushButton;
class QTimer;

// Die eigentliche Ablagefläche.
class DropArea : public QWidget {
	Q_OBJECT

public:
	// Next: Etwas ist live, und etwas Neues wartet auf die Freigabe.
	enum class State { Empty, Ready, Live, Next };

	explicit DropArea(QWidget *parent = nullptr);

	void setContent(State state, const QString &name, const QPixmap &preview);
	void setPreview(const QPixmap &preview);
	void setMessage(const QString &message);
	const QString &currentMessage() const { return message; }

	QSize sizeHint() const override { return {240, 160}; }

signals:
	void fileDropped(const QString &path);
	void addressesDropped(const QStringList &urls);
	void imageDropped(const QImage &image);
	void clicked();
	void rightClicked();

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
	Qt::MouseButton pressed = Qt::NoButton;
};

class DropDock : public QWidget {
	Q_OBJECT

public:
	explicit DropDock(QWidget *parent = nullptr);
	~DropDock() override;

	static MediaKind kindOf(const QString &path);
	static QString firstSupportedFile(const QMimeData *mime);
	static bool isSupported(const QMimeData *mime);

	// Entfernt alles, auch was noch wartet oder lädt.
	void clear();
	// Beim Beenden von OBS: entfernt alles und gibt es sofort frei.
	void shutdown();

	DropArea *dropArea() const { return area; }
	bool isLive() const { return shown.overlay != nullptr; }
	bool isWaiting() const { return waiting.overlay != nullptr; }
	bool isLoading() const { return downloader->isActive(); }

private:
	struct Entry {
		std::unique_ptr<Overlay> overlay;
		QString path;
		QString name;
		QPixmap preview;
		std::unique_ptr<VideoPreview> search; // sucht noch nach einem Bild
		int searchId = 0;
	};

	std::unique_ptr<Overlay> createOverlay();
	void retire(Entry &entry);
	void applyRect();
	QStringList filesInUse() const;
	void onEnded(const OBSWeakSource &ended);
	void removeShown();
	void openFile(const QString &path);
	void openAddresses(const QStringList &urls);
	void openImage(const QImage &image);
	void open(const QString &path, MediaKind kind, const QString &name, bool fromWeb);
	void onProgress(int percent);
	void onDownloadFailed(Downloader::Error error);
	void onClick();
	void goLive();
	void refresh();
	void searchPreview(Entry &entry);
	void showPreview(int searchId, const QImage &image);
	void checkPicture();
	void editPosition();
	void editVolume();
	void updateVolumeText();
	void checkForUpdates();
	void showUpdate(const QString &version);
	void buildMenu(class QMenu *menu);

	Settings settings;
	Entry shown;   // auf dem Stream
	Entry waiting; // wartet auf die Freigabe
	int lastSearch = 0;
	std::vector<std::unique_ptr<Overlay>> retired;
	OBSSignal videoReset;
	DropArea *area;
	QTimer *pictureCheck;
	int pictureChecks = 0;
	QAction *volumeAction = nullptr;
	Downloader *downloader;
	UpdateCheck *updates;
	QPushButton *updateButton;
};
