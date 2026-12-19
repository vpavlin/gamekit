// Basecamp Battleship's view harness: renders ui/qml/Main.qml offscreen against the REAL host +
// gk::mp layer, in-process, with hosts over gk::loopback (no Logos SDK, no network). The view is
// "alice"; "bob" joins her room, deploys a fixed fleet, and fires misses on his turn. "carol" waits
// as an open table so the lobby screenshot shows the open-tables list.
#include <QGuiApplication>
#include <QQuickView>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlExpression>
#include <QQuickItem>
#include <QJSValue>
#include <QTimer>
#include <QTemporaryDir>
#include <QImage>
#include <QUrl>
#include <QVariant>
#include <memory>
#include <mutex>
#include <string>
#include "bb_host.h"
#include "mp.h"

class Bridge : public QObject {
    Q_OBJECT
public:
    std::shared_ptr<gk::mp::LoopbackHub> hub = std::make_shared<gk::mp::LoopbackHub>();
    std::shared_ptr<std::mutex> hubMutex = std::make_shared<std::mutex>();
    struct LockedNet : gk::mp::Net {
        std::unique_ptr<gk::mp::Net> in;
        std::shared_ptr<std::mutex> m;
        void subscribe(const std::string& t, OnMessage on) override {
            std::lock_guard<std::mutex> l(*m);
            in->subscribe(t, std::move(on));
        }
        bool send(const std::string& t, const std::string& b, std::string& why) override {
            std::lock_guard<std::mutex> l(*m);
            return in->send(t, b, why);
        }
        int historyPage(const std::string& t, int64_t s, int64_t u, const OnStored& on, bool& more) override {
            std::lock_guard<std::mutex> l(*m);
            return in->historyPage(t, s, u, on, more);
        }
    };
    QTemporaryDir dirA, dirB, dirC;
    std::unique_ptr<bb::Host> alice, bob, carol;
    int calls = 0;

    static std::vector<bb::Ship> aliceFleet() {
        return {{bb::Carrier, 0, 0, 0}, {bb::Battleship, 2, 0, 0}, {bb::Cruiser, 4, 3, 0},
                {bb::Submarine, 6, 5, 0}, {bb::Destroyer, 9, 7, 0}};
    }
    static std::vector<bb::Ship> bobFleet() {
        return {{bb::Carrier, 5, 0, 0}, {bb::Battleship, 0, 7, 0}, {bb::Cruiser, 6, 0, 0},
                {bb::Submarine, 2, 5, 0}, {bb::Destroyer, 4, 8, 0}};
    }

    bb::Host::Factory factory() {
        auto h = hub;
        auto m = hubMutex;
        return [h, m]() -> std::unique_ptr<gk::mp::Net> {
            auto n = std::make_unique<LockedNet>();
            n->in = gk::mp::loopback(h);
            n->m = m;
            return n;
        };
    }

    void pump() {
        std::lock_guard<std::mutex> l(*hubMutex);
        hub->deliver();
    }

    Bridge() {
        alice = std::make_unique<bb::Host>(dirA.path().toStdString(), factory());
        bob = std::make_unique<bb::Host>(dirB.path().toStdString(), factory());
        carol = std::make_unique<bb::Host>(dirC.path().toStdString(), factory());
        alice->setName("alice");
        bob->setName("bob");
        carol->setName("carol");
        // carol is waiting for an opponent, announced on the shared tables topic (the lobby shows her)
        std::string why;
        carol->create(why);
        auto* t = new QTimer(this);
        connect(t, &QTimer::timeout, this, [this] { tick(); });
        t->start(100);
    }

    void tick() {
        pump();
        const nlohmann::json sa = alice->state();
        if (!sa.value("open", false)) return;
        const std::string room = sa.value("room", std::string());
        const nlohmann::json sb0 = bob->state();
        std::string why;
        if (!sb0.value("open", false)) bob->joinRoom(room, why);
        const nlohmann::json sb = bob->state();
        if (!sb.value("started", false)) { pump(); return; }
        if (sb.value("phase", std::string()) == "place") {
            if (sb["myShips"].empty()) bob->place(bobFleet(), why);
        }
        const nlohmann::json sb2 = bob->state();
        if (sb2.value("phase", std::string()) == "shoot") {
            const bb::Bits abits = bb::bitsOf(aliceFleet());
            bool used[bb::kCells] = {false};
            for (const auto& o : sb2["outgoing"]) {
                const int c = o.value("cell", -1);
                if (c >= 0 && c < bb::kCells) used[c] = true;
            }
            for (int c = 0; c < bb::kCells; c++) {
                if (abits[c] || used[c]) continue;
                bob->shoot(c, why);
                break;
            }
        }
        pump();
    }

    Q_INVOKABLE void callModuleAsync(QString, QString method, QVariantList args, QJSValue cb, int) {
        std::vector<std::string> a;
        for (const auto& v : args) a.push_back(v.toString().toStdString());
        calls++;
        using nlohmann::json;
        json out;
        std::string why;
        const std::string m = method.toStdString();
        if (m == "state" || m == "snapshot") {
            pump();
            out = alice->state();
        } else if (m == "setName") {
            alice->setName(a.empty() ? "" : a[0]);
            out = {{"ok", true}, {"name", alice->state().value("name", std::string())}};
        } else if (m == "create") {
            if (!alice->create(why).empty()) out = alice->state(); else out = {{"ok", false}, {"error", why}};
        } else if (m == "join") {
            if (alice->joinRoom(a.empty() ? "" : a[0], why)) out = alice->state(); else out = {{"ok", false}, {"error", why}};
        } else if (m == "start") {
            out = alice->state();
        } else if (m == "place") {
            std::vector<bb::Ship> ships;
            const json sj = json::parse(a.empty() ? "" : a[0], nullptr, false);
            if (sj.is_array())
                for (const auto& x : sj)
                    if (x.is_object())
                        ships.push_back({x.value("type", -1), x.value("row", -1), x.value("col", -1), x.value("rot", 0)});
            if (alice->place(ships, why)) out = alice->state(); else out = {{"ok", false}, {"error", why}};
        } else if (m == "shoot") {
            int c = -1;
            try { c = a.empty() ? -1 : std::stoi(a[0]); } catch (...) { c = -1; }
            if (alice->shoot(c, why)) out = alice->state(); else out = {{"ok", false}, {"error", why}};
        } else if (m == "leave") {
            alice->leave();
            out = alice->state();
        } else if (m == "deliveryReconnect") {
            out = {{"ok", true}};
        } else {
            out = {{"ok", false}, {"error", "unknown method " + m}};
        }
        pump();
        QString res = QString::fromStdString(out.dump());
        QTimer::singleShot(1, this, [cb, res]() mutable { if (cb.isCallable()) cb.call({QJSValue(res)}); });
    }
};

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    if (argc < 4) { fprintf(stderr, "usage: harness Main.qml shots-dir \"step;;step;;...\"\n"); return 2; }
    Bridge b;
    QQuickView v;
    v.rootContext()->setContextProperty("logos", &b);
    v.setResizeMode(QQuickView::SizeRootObjectToView);
    v.resize(qEnvironmentVariableIntValue("WIN_W") ? qEnvironmentVariableIntValue("WIN_W") : 1120,
             qEnvironmentVariableIntValue("WIN_H") ? qEnvironmentVariableIntValue("WIN_H") : 760);
    QObject::connect(v.engine(), &QQmlEngine::warnings, [](const QList<QQmlError>& w) {
        for (auto& e : w) if (!e.toString().contains("QSettings") && !e.toString().contains("application identifiers"))
            fprintf(stderr, "QMLWARN %s\n", qPrintable(e.toString()));
    });
    v.setSource(QUrl::fromLocalFile(argv[1]));
    if (v.status() != QQuickView::Ready) {
        for (auto& e : v.errors()) fprintf(stderr, "ERR %s\n", qPrintable(e.toString()));
        return 1;
    }
    v.show();
    const QString out = argv[2];
    const QStringList steps = QString(argv[3]).split(";;");
    int i = 0;
    const int stepMs = qEnvironmentVariableIntValue("STEP_MS") ? qEnvironmentVariableIntValue("STEP_MS") : 1400;
    auto* t = new QTimer(&app);
    QObject::connect(t, &QTimer::timeout, [&]() {
        v.grabWindow().save(QString("%1/%2.png").arg(out).arg(i, 2, 10, QChar('0')));
        const auto st = b.alice->state();
        fprintf(stderr, "shot %d: phase %s started %d you %d over %d winner %d outgoing %zu, %d calls\n", i,
                st.value("phase", std::string("-")).c_str(), (int)st.value("started", false), st.value("you", -9),
                (int)st.value("over", false), st.value("winner", -9), st.value("outgoing", nlohmann::json::array()).size(),
                b.calls);
        if (i >= steps.size()) { app.quit(); return; }
        QQmlExpression ex(QQmlEngine::contextForObject(v.rootObject()), v.rootObject(), steps[i]);
        const QVariant got = ex.evaluate();
        if (ex.hasError()) fprintf(stderr, "STEPERR %s: %s\n", qPrintable(steps[i]), qPrintable(ex.error().toString()));
        else if (got.isValid() && !got.toString().isEmpty()) fprintf(stderr, "STEP %d -> %s\n", i, qPrintable(got.toString()));
        i++;
    });
    t->start(stepMs);
    return app.exec();
}
#include "harness.moc"
