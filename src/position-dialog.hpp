#pragma once

#include "overlay.hpp"

#include <QDialog>
#include <QRectF>
#include <QWidget>

class QSpinBox;

// Verkleinerte Stream-Fläche, in der ein Rahmen aufgezogen, verschoben und
// an den Ecken verändert werden kann. Rechnet in Stream-Pixeln.
class CanvasWidget : public QWidget {
	Q_OBJECT

public:
	CanvasWidget(QSize canvas, QRectF frame, QWidget *parent = nullptr);

	QRectF frame() const { return current; }
	void setFrame(const QRectF &frame);

	QSize sizeHint() const override { return {640, 380}; }

signals:
	void frameChanged(const QRectF &frame);

protected:
	void paintEvent(QPaintEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void mouseReleaseEvent(QMouseEvent *event) override;

private:
	enum class Drag { None, Span, Move };

	QRectF area() const;
	QPointF toCanvas(const QPointF &pos) const;
	QRectF toWidget(const QRectF &frame) const;
	int cornerAt(const QPointF &pos) const;
	void updateCursor(const QPointF &pos);

	QSize canvas;
	QRectF current;
	QRectF before;
	QPointF anchor;
	Drag drag = Drag::None;
};

class PositionDialog : public QDialog {
	Q_OBJECT

public:
	PositionDialog(QSize canvas, const OverlayRect &rect, QWidget *parent = nullptr);

	OverlayRect rect() const;

private:
	void showFrame(const QRectF &frame);
	void fillFields(const QRectF &frame);
	void readFields();

	QSize canvas;
	QSize wanted; // eingestellte Größe, auch wenn sie gerade nicht ganz passt
	CanvasWidget *view;
	QSpinBox *x;
	QSpinBox *y;
	QSpinBox *w;
	QSpinBox *h;
};
