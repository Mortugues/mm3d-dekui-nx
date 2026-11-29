// Round-trip DekUI's shipped presentation defaults through Settings::Load/Save.
#include <cstdio>
#include "mm3d/settings.h"
int main(int argc, char** argv) {
    MM3D::Settings a;
    if (!a.Load(QString::fromUtf8(argv[1]))) { std::puts("load defaults failed"); return 1; }
    if (!a.Save(QString::fromUtf8(argv[2]))) { std::puts("save failed"); return 2; }
    MM3D::Settings b;
    if (!b.Load(QString::fromUtf8(argv[2]))) { std::puts("reload failed"); return 3; }
    if (!b.Save(QString::fromUtf8(argv[3]))) { std::puts("second save failed"); return 4; }
    std::puts("settings round trip ok");
    return 0;
}
