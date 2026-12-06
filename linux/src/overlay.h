// The HTML overlay: a QtWebEngine page of fixed size 1920 x 1080 with a transparent background, rendered
// off screen. Its picture (with alpha) is taken 30 times a second; its sound goes to a private sink.
#pragma once
#include <QEvent>
#include <QImage>
#include <QMutex>
#include <QObject>
#include <QTimer>
#include <QUrl>
#include <QWidget>

class QWebEngineProfile;
class QWebEnginePage;
class QWebEngineView;

class Overlay : public QObject
{
    Q_OBJECT
public:
    static constexpr int kWidth = 1920, kHeight = 1080;

    explicit Overlay(QObject* parent = nullptr);
    ~Overlay() override;

    // A web address or a file path ("example.com/page", "https://...", "/home/me/overlay.html"); empty = none.
    static QUrl ParseSource(const QString& text);

    void SetSource(const QString& text);
    void SetEnabled(bool on);
    void Reload();
    bool Enabled() const { return enabled_; }

    // Newest picture, ARGB32_Premultiplied, kWidth x kHeight; null while the overlay is off. Thread safe.
    QImage Latest() const;

    // Input for the "Interact" window (mouse and keyboard go to the page).
    void SendMouse(QEvent::Type type, const QPointF& pos, Qt::MouseButton button, Qt::MouseButtons buttons, Qt::KeyboardModifiers mods);
    void SendWheel(const QPointF& pos, const QPoint& angleDelta, Qt::KeyboardModifiers mods);
    void SendKey(QEvent::Type type, int key, Qt::KeyboardModifiers mods, const QString& text);

    QWebEngineView* View() const { return view_; }

private:
    void Apply();
    void Tick();
    QObject* Target() const;

    QWebEngineProfile* profile_ = nullptr;
    QWebEnginePage* page_ = nullptr;
    QWebEngineView* view_ = nullptr;
    QTimer timer_;
    QString source_;
    bool enabled_ = false;
    mutable QMutex mutex_;
    QImage latest_;
};

// A window that shows the overlay picture and passes mouse and keyboard to the page.
class InteractWindow : public QWidget
{
    Q_OBJECT
public:
    explicit InteractWindow(Overlay* overlay, QWidget* parent = nullptr);

signals:
    void closed();

protected:
    void paintEvent(QPaintEvent*) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void keyReleaseEvent(QKeyEvent* e) override;
    void closeEvent(QCloseEvent* e) override;

private:
    QRectF Picture() const;
    QPointF ToPage(const QPointF& p) const;

    Overlay* overlay_;
    QTimer timer_;
};
