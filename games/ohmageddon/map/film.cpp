// Draws a tape (OHMAGEDDON_TAPE: every frame a real match gave a player's view) with the real view, one
// picture per sixtieth of a second however long each takes, and writes raw RGBA to stdout. See film.sh.
#include <QAnimationDriver>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QJSValue>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickView>
#include <cstdio>
class Clock : public QAnimationDriver { public: qint64 t = 0; void advance() override { advanceAnimation(); } qint64 elapsed() const override { return t; } };
class Bridge : public QObject { Q_OBJECT public: Q_INVOKABLE void callModuleAsync(QString, QString, QVariantList, QJSValue, int) {} };
int main(int argc, char** argv) {
    QGuiApplication app(argc, argv); if (argc < 6) return 2; const int w = atoi(argv[3]), h = atoi(argv[4]), from = atoi(argv[5]), n = argc > 6 ? atoi(argv[6]) : 1 << 30; Clock c; c.install(); Bridge b; QQuickView v; v.rootContext()->setContextProperty("logos", &b); v.setResizeMode(QQuickView::SizeRootObjectToView); v.resize(w, h);
    QObject::connect(v.engine(), &QQmlEngine::warnings, [](const QList<QQmlError>& e) { for (auto& x : e) fprintf(stderr, "QML %s\n", qPrintable(x.toString())); });
    v.setSource(QUrl::fromLocalFile(argv[1])); if (v.status() != QQuickView::Ready) return 1; v.show(); auto run = [&](const QString& s) { QQmlExpression x(QQmlEngine::contextForObject(v.rootObject()), v.rootObject(), s); x.evaluate(); if (x.hasError()) fprintf(stderr, "%s\n", qPrintable(x.error().toString())); };
    run("film = true; quality = 2; mode = 'playing'; view.scale3d = 1; view.detail = 2; note = ''"); QFile f(argv[2]); if (!f.open(QIODevice::ReadOnly)) return 1; int i = 0, done = 0; FILE* out = stdout;
    while (!f.atEnd() && done < n) { const QByteArray l = f.readLine().trimmed(); i++; const bool draw = i >= from; if (!draw && i % 30 && !l.contains("\"roster\"")) continue; v.rootObject()->setProperty("tapeLine", QString::fromUtf8(l)); run("took(JSON.parse(tapeLine)); view.time += 1/60"); if (!draw) continue; c.t = (qint64)(done * 1000.0 / 60); c.advance(); app.processEvents(); QImage g = v.grabWindow().convertToFormat(QImage::Format_RGBA8888); for (int y = 0; y < g.height(); y++) fwrite(g.constScanLine(y), 1, (size_t)g.width() * 4, out); if (++done % 300 == 0) fprintf(stderr, "%d frames, %dx%d\n", done, g.width(), g.height()); }
    return 0;
}
#include "film.moc"
