#include "drop-dock.hpp"
#include "position-dialog.hpp"

#include <obs-module.h>
#include <plugin-support.h>

#include <QActionGroup>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QFileInfo>
#include <QImageReader>
#include <QInputDialog>
#include <QLocale>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace {
constexpr int PREVIEW_SIZE = 480;
constexpr int PICTURE_CHECK_MS = 3000;
constexpr int UPDATE_DELAY_MS = 5000; // OBS erst in Ruhe starten lassen

QString text(const char *key)
{
	return QString::fromUtf8(obs_module_text(key));
}

QPixmap loadPreview(const QString &path)
{
	QImageReader reader(path);
	reader.setAutoTransform(true);
	const QSize size = reader.size();
	if (size.isValid() && (size.width() > PREVIEW_SIZE || size.height() > PREVIEW_SIZE))
		reader.setScaledSize(size.scaled(PREVIEW_SIZE, PREVIEW_SIZE, Qt::KeepAspectRatio));
	return QPixmap::fromImageReader(&reader);
}
} // namespace

/* ------------------------------------------------------------------------- */

DropArea::DropArea(QWidget *parent) : QWidget(parent)
{
	setAcceptDrops(true);
	setMinimumSize(120, 80);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void DropArea::setContent(State state_, const QString &name_, const QPixmap &preview_)
{
	state = state_;
	name = name_;
	preview = preview_;
	message.clear();
	setCursor(state == State::Empty ? Qt::ArrowCursor : Qt::PointingHandCursor);
	update();
}

void DropArea::setMessage(const QString &message_)
{
	message = message_;
	update();
}

void DropArea::dragEnterEvent(QDragEnterEvent *event)
{
	if (!DropDock::isSupported(event->mimeData()))
		return;

	// Immer kopieren: Der Explorer darf die Datei nicht verschieben.
	event->setDropAction(Qt::CopyAction);
	event->accept();
	hovering = true;
	update();
}

void DropArea::dragMoveEvent(QDragMoveEvent *event)
{
	event->setDropAction(Qt::CopyAction);
	event->accept();
}

void DropArea::dragLeaveEvent(QDragLeaveEvent *)
{
	hovering = false;
	update();
}

void DropArea::dropEvent(QDropEvent *event)
{
	hovering = false;
	update();

	const QMimeData *mime = event->mimeData();
	if (!DropDock::isSupported(mime))
		return;

	event->setDropAction(Qt::CopyAction);
	event->accept();

	const QString path = DropDock::firstSupportedFile(mime);
	const QStringList urls = Downloader::candidates(mime);
	if (!path.isEmpty())
		emit fileDropped(path);
	else if (!urls.isEmpty())
		emit addressesDropped(urls);
	else
		emit imageDropped(qvariant_cast<QImage>(mime->imageData()));
}

void DropArea::mousePressEvent(QMouseEvent *event)
{
	pressed = event->button() == Qt::LeftButton;
}

void DropArea::mouseReleaseEvent(QMouseEvent *event)
{
	if (event->button() != Qt::LeftButton)
		return;
	const bool hit = pressed && rect().contains(event->position().toPoint());
	pressed = false;
	if (hit)
		emit clicked();
}

void DropArea::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::SmoothPixmapTransform);

	const QColor live(220, 60, 60);
	const QColor ready(230, 170, 40);
	const QColor accent(70, 150, 255);

	QColor border = palette().color(QPalette::Disabled, QPalette::WindowText);
	if (hovering)
		border = accent;
	else if (state == State::Live)
		border = live;
	else if (state == State::Ready)
		border = ready;

	const QRectF frame = QRectF(rect()).adjusted(2, 2, -2, -2);
	p.setPen(QPen(border, 2, state == State::Empty ? Qt::DashLine : Qt::SolidLine));
	p.setBrush(hovering ? QColor(70, 150, 255, 40) : QColor(0, 0, 0, 0));
	p.drawRoundedRect(frame, 6, 6);

	const int line = fontMetrics().height();
	QRect inner = rect().adjusted(8, 8, -8, -8);
	p.setPen(palette().color(QPalette::WindowText));

	if (state == State::Empty) {
		p.drawText(inner, Qt::AlignCenter | Qt::TextWordWrap, message.isEmpty() ? text("Dock.Empty") : message);
		return;
	}

	const QRect head(inner.left(), inner.top(), inner.width(), line);
	const QRect foot(inner.left(), inner.bottom() - line + 1, inner.width(), line);
	const QRect middle = inner.adjusted(0, line + 4, 0, -(line + 4));

	p.setPen(state == State::Live ? live : ready);
	p.drawText(head, Qt::AlignCenter, text(state == State::Live ? "Dock.Live" : "Dock.Ready"));
	p.setPen(palette().color(QPalette::WindowText));

	const QString shown = fontMetrics().elidedText(name, Qt::ElideMiddle, inner.width());
	if (!message.isEmpty()) {
		p.drawText(middle, Qt::AlignCenter | Qt::TextWordWrap, message);
		p.drawText(foot, Qt::AlignCenter, shown);
	} else if (!preview.isNull() && middle.height() > 10) {
		const QSize size = preview.size().scaled(middle.size(), Qt::KeepAspectRatio);
		QRect target(QPoint(0, 0), size);
		target.moveCenter(middle.center());
		p.drawPixmap(target, preview);
		p.drawText(foot, Qt::AlignCenter, shown);
	} else {
		p.drawText(middle, Qt::AlignCenter | Qt::TextWordWrap, shown);
	}
}

/* ------------------------------------------------------------------------- */

DropDock::DropDock(QWidget *parent)
	: QWidget(parent),
	  overlay([this](OBSWeakSource ended) {
		  // Kommt aus einem OBS-Thread, deshalb in den UI-Thread wechseln.
		  QMetaObject::invokeMethod(
			  this,
			  [this, ended] {
				  if (overlay.isCurrent(ended))
					  unload();
			  },
			  Qt::QueuedConnection);
	  })
{
	settings.load();
	overlay.setRect(settings.rect);
	overlay.setAudioMode(settings.audioMode);
	overlay.setVolume(settings.volumeDb);

	area = new DropArea(this);
	connect(area, &DropArea::fileDropped, this, &DropDock::openFile);
	connect(area, &DropArea::addressesDropped, this, &DropDock::openAddresses);
	connect(area, &DropArea::imageDropped, this, &DropDock::openImage);

	downloader = new Downloader(this);
	connect(downloader, &Downloader::progress, this, &DropDock::onProgress);
	connect(downloader, &Downloader::finished, this, &DropDock::open);
	connect(downloader, &Downloader::failed, this, &DropDock::onDownloadFailed);
	connect(area, &DropArea::clicked, this, &DropDock::onClick);

	updates = new UpdateCheck(this);
	connect(updates, &UpdateCheck::available, this, &DropDock::showUpdate);
	updateButton = new QPushButton(this);
	updateButton->setObjectName("updateButton");
	// Der Text darf das Dock nicht breiter machen.
	updateButton->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
	updateButton->hide();
	connect(updateButton, &QPushButton::clicked, this, [] { QDesktopServices::openUrl(QUrl(UpdateCheck::PAGE)); });
	QTimer::singleShot(UPDATE_DELAY_MS, this, &DropDock::checkForUpdates);

	auto *button = new QToolButton(this);
	button->setText(text("Menu.Button"));
	button->setPopupMode(QToolButton::InstantPopup);
	button->setToolButtonStyle(Qt::ToolButtonTextOnly);
	button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	auto *menu = new QMenu(button);
	buildMenu(menu);
	button->setMenu(menu);

	pictureCheck = new QTimer(this);
	pictureCheck->setSingleShot(true);
	pictureCheck->setInterval(PICTURE_CHECK_MS);
	connect(pictureCheck, &QTimer::timeout, this, &DropDock::checkPicture);

	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(4, 4, 4, 4);
	layout->addWidget(area, 1);
	layout->addWidget(button);
	layout->addWidget(updateButton);

	refresh();
}

DropDock::~DropDock()
{
	overlay.clear();
}

MediaKind DropDock::kindOf(const QString &path)
{
	static const QStringList images = {"bmp", "tga", "png", "jpeg", "jpg", "gif", "psd", "webp", "avif",
#ifdef _WIN32
					   "jxr",
#endif
	};
	static const QStringList videos = {"mp4", "m4v", "mov", "mkv", "webm", "avi", "flv",
					   "ts",  "mxf", "mpg", "mpeg", "wmv"};

	const QString suffix = QFileInfo(path).suffix().toLower();
	if (images.contains(suffix))
		return MediaKind::Image;
	if (videos.contains(suffix))
		return MediaKind::Video;
	return MediaKind::None;
}

QString DropDock::firstSupportedFile(const QMimeData *mime)
{
	if (!mime || !mime->hasUrls())
		return {};

	for (const QUrl &url : mime->urls()) {
		if (!url.isLocalFile())
			continue;
		const QString path = url.toLocalFile();
		if (kindOf(path) != MediaKind::None && QFileInfo(path).isFile())
			return path;
	}
	return {};
}

bool DropDock::isSupported(const QMimeData *mime)
{
	return !firstSupportedFile(mime).isEmpty() || !Downloader::candidates(mime).isEmpty() ||
	       (mime && mime->hasImage());
}

void DropDock::openFile(const QString &path)
{
	downloader->abort();
	open(path, kindOf(path), QFileInfo(path).fileName());
}

// Was gerade live ist, bleibt stehen, bis der Download fertig ist.
void DropDock::openAddresses(const QStringList &urls)
{
	downloader->start(urls, overlay.isLoaded() ? filePath : QString());
	onProgress(-1);
}

void DropDock::openImage(const QImage &image)
{
	downloader->abort();
	const QString path =
		image.isNull() ? QString() : downloader->saveImage(image, overlay.isLoaded() ? filePath : QString());
	if (path.isEmpty())
		area->setMessage(text("Error.Download"));
	else
		open(path, MediaKind::Image, text("Browser.Image"));
}

void DropDock::onProgress(int percent)
{
	area->setMessage(percent < 0 ? text("Browser.Loading") : text("Browser.LoadingPercent").arg(percent));
}

void DropDock::onDownloadFailed(Downloader::Error error)
{
	switch (error) {
	case Downloader::Error::Network:
		area->setMessage(text("Error.Download"));
		break;
	case Downloader::Error::NotMedia:
		area->setMessage(text("Error.NotMedia"));
		break;
	case Downloader::Error::TooLarge:
		area->setMessage(text("Error.TooLarge"));
		break;
	}
}

void DropDock::open(const QString &path, MediaKind kind, const QString &name)
{
	pictureCheck->stop();
	filePath = path;
	fileName = name;
	preview = kind == MediaKind::Image ? loadPreview(path) : QPixmap();

	if (!overlay.prepare(path.toStdString(), kind, settings.loopVideos)) {
		refresh();
		area->setMessage(text("Error.Open").arg(fileName));
		return;
	}

	if (settings.instantLive)
		goLive();
	else
		refresh();
}

void DropDock::onClick()
{
	if (downloader->isActive()) {
		// Bricht nur den Download ab, das laufende Bild bleibt.
		downloader->abort();
		refresh();
	} else if (overlay.isLive()) {
		clear();
	} else if (overlay.isLoaded()) {
		goLive();
	}
}

void DropDock::goLive()
{
	const bool ok = overlay.show();
	if (!ok)
		overlay.clear();
	refresh();

	if (ok)
		pictureCheck->start();
	else
		area->setMessage(text("Error.Open").arg(fileName));
}

void DropDock::clear()
{
	downloader->abort();
	unload();
}

// Entfernt nur die Anzeige. Ein laufender Download geht weiter.
void DropDock::unload()
{
	pictureCheck->stop();
	overlay.clear();
	refresh();
	if (downloader->isActive())
		onProgress(-1);
}

void DropDock::refresh()
{
	if (overlay.isLive()) {
		area->setContent(DropArea::State::Live, fileName, preview);
	} else if (overlay.isLoaded()) {
		area->setContent(DropArea::State::Ready, fileName, preview);
	} else {
		preview = QPixmap();
		area->setContent(DropArea::State::Empty, {}, {});
	}
}

// Kaputte Dateien melden keinen Fehler, sie haben nur keine Bildgröße.
void DropDock::checkPicture()
{
	if (!overlay.isLive() || overlay.hasPicture())
		return;

	obs_log(LOG_WARNING, "file has no picture, removing overlay");
	const QString failed = fileName;
	unload();
	area->setMessage(text("Error.Open").arg(failed));
}

void DropDock::editPosition()
{
	obs_video_info ovi;
	if (!obs_get_video_info(&ovi))
		return;

	PositionDialog dialog(QSize((int)ovi.base_width, (int)ovi.base_height), settings.rect, this);
	if (dialog.exec() != QDialog::Accepted)
		return;

	settings.rect = dialog.rect();
	settings.save();
	overlay.setRect(settings.rect);
}

void DropDock::editVolume()
{
	bool ok = false;
	const double db = QInputDialog::getDouble(this, text("Volume.Title"), text("Volume.Hint"), settings.volumeDb,
						  Settings::MIN_DB, Settings::MAX_DB, 1, &ok, Qt::WindowFlags(), 0.5);
	if (!ok)
		return;

	settings.volumeDb = db;
	settings.save();
	overlay.setVolume(db);
	updateVolumeText();
}

void DropDock::updateVolumeText()
{
	volumeAction->setText(text("Menu.Volume").arg(QLocale().toString(settings.volumeDb, 'f', 1)));
}

void DropDock::checkForUpdates()
{
	if (!settings.checkUpdates)
		return;

	QString address = UpdateCheck::API;
	updates->start(address, PLUGIN_VERSION);
}

void DropDock::showUpdate(const QString &version)
{
	// Kann eintreffen, nachdem die Suche abgeschaltet wurde.
	if (!settings.checkUpdates)
		return;
	updateButton->setText(text("Update.Available").arg(version));
	updateButton->setToolTip(UpdateCheck::PAGE);
	updateButton->show();
}

void DropDock::buildMenu(QMenu *menu)
{
	menu->addAction(text("Menu.Position"), this, &DropDock::editPosition);
	menu->addSeparator();

	auto *approve = menu->addAction(text("Menu.Approve"));
	approve->setCheckable(true);
	approve->setChecked(!settings.instantLive);
	connect(approve, &QAction::toggled, this, [this](bool on) {
		settings.instantLive = !on;
		settings.save();
	});

	auto *loop = menu->addAction(text("Menu.Loop"));
	loop->setCheckable(true);
	loop->setChecked(settings.loopVideos);
	connect(loop, &QAction::toggled, this, [this](bool on) {
		settings.loopVideos = on;
		settings.save();
		overlay.setLoop(on);
	});

	menu->addSeparator();
	volumeAction = menu->addAction(QString(), this, &DropDock::editVolume);
	volumeAction->setObjectName("volumeAction");
	updateVolumeText();

	auto *audio = menu->addMenu(text("Menu.Audio"));
	auto *group = new QActionGroup(audio);
	const std::pair<const char *, AudioMode> modes[] = {
		{"Audio.StreamOnly", AudioMode::StreamOnly},
		{"Audio.StreamAndMonitor", AudioMode::StreamAndMonitor},
		{"Audio.MonitorOnly", AudioMode::MonitorOnly},
	};
	for (const auto &[key, mode] : modes) {
		auto *action = audio->addAction(text(key));
		action->setCheckable(true);
		action->setChecked(settings.audioMode == mode);
		group->addAction(action);
		connect(action, &QAction::triggered, this, [this, mode = mode] {
			settings.audioMode = mode;
			settings.save();
			overlay.setAudioMode(mode);
		});
	}

	menu->addSeparator();
	auto *search = menu->addAction(text("Menu.Updates"));
	search->setCheckable(true);
	search->setChecked(settings.checkUpdates);
	connect(search, &QAction::toggled, this, [this](bool on) {
		settings.checkUpdates = on;
		settings.save();
		if (on)
			checkForUpdates();
		else
			updateButton->hide();
	});
}
