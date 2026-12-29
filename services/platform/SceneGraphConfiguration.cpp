#include "SceneGraphConfiguration.h"
#include <QByteArrayView>
#include <QtCore/qglobal.h>

namespace EchoMusic
{
void configureSceneGraph()
{
    // Qt's window-sized heuristic can reserve a mostly empty 32 MiB atlas at
    // DPR 2. Keep an 8 MiB default; larger/full-atlas images still use Qt's
    // normal independent-texture fallback without reducing image resolution.
    if (!qEnvironmentVariableIsSet("QSG_ATLAS_WIDTH"))
        qputenv("QSG_ATLAS_WIDTH", "2048");
    if (!qEnvironmentVariableIsSet("QSG_ATLAS_HEIGHT"))
        qputenv("QSG_ATLAS_HEIGHT", "1024");
    // Qt 6.12 grows each distance-field page by uploading a new zero-filled
    // texture. On macOS, repeated growth toward 2048 leaves large temporary
    // buffers in malloc. Keep room for dense CJK text across Qt's three
    // pages without reducing glyph resolution or changing the image atlas.
    if (!qEnvironmentVariableIsSet("QSG_DISTANCEFIELD_MAX_TEXTURE_SIZE")) {
#ifdef Q_OS_MACOS
        qputenv("QSG_DISTANCEFIELD_MAX_TEXTURE_SIZE", "1600");
#else
        qputenv("QSG_DISTANCEFIELD_MAX_TEXTURE_SIZE", "2048");
#endif
    }
}
} // namespace EchoMusic
