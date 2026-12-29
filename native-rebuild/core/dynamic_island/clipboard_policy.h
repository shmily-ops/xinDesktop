#pragma once

namespace lume::dynamic_island {
struct ClipboardPolicy {
    enum class Order { Recent, FirstCopy, MostUsed };
    Order order = Order::Recent;
    int days = 0;
    bool clearOnExit = false;
    bool text = true, links = true, images = true, files = true;
    bool Valid() const {
        return (days == 0 || days == 1 || days == 7 || days == 30) &&
            order >= Order::Recent && order <= Order::MostUsed;
    }
};
}
