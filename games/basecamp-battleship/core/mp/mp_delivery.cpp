#include "mp_delivery.h"
#include "delivery_node.h"
#include <vector>

namespace gk::mp {

namespace {
struct DeliveryNet : Net {
    gk::DeliveryNode& node;
    std::vector<uint64_t> joined;
    explicit DeliveryNet(const std::string& me) : node(gk::DeliveryNode::get(me)) {}
    ~DeliveryNet() override { for (uint64_t h : joined) node.leave(h); }

    void subscribe(const std::string& topic, OnMessage on) override {
        joined.push_back(node.join(topic, [on](const std::string&, std::vector<unsigned char> bytes) {
            on(std::string(bytes.begin(), bytes.end()));
        }));
    }
    bool send(const std::string& topic, const std::string& bytes, std::string& why) override {
        return node.send(topic, std::vector<unsigned char>(bytes.begin(), bytes.end()), why);
    }
    int historyPage(const std::string& topic, int64_t sinceMs, int64_t untilMs, const OnStored& on, bool& more) override {
        return node.history(topic, sinceMs, untilMs, [&on](const std::string&, std::vector<unsigned char> bytes, int64_t at) {
            on(std::string(bytes.begin(), bytes.end()), at);
        }, more);
    }
};
}

std::unique_ptr<Net> deliveryNet(const std::string& me) { return std::make_unique<DeliveryNet>(me); }

}
