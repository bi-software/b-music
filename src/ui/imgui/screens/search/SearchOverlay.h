#pragma once

namespace SearchOverlay {

    void open();
    void close();
    void toggle();
    bool isOpen();
    bool hotSearchEnabled();
    void setHotSearchEnabled(bool on);
}
