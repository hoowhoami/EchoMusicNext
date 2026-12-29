#include "EchoSkeletonSweep.h"
#include <QSGGeometryNode>
#include <QSGMaterial>
#include <QSGMaterialShader>
#include <array>
#include <cstring>

namespace EchoMusic
{
namespace
{
struct Vertex
{
    float x, y, u, v, width, height, radius;
};
const QSGGeometry::AttributeSet &attributes()
{
    using A = QSGGeometry::Attribute;
    static const A fields[] = {
        A::create(0, 2, QSGGeometry::FloatType, true),
        A::create(1, 2, QSGGeometry::FloatType),
        A::create(2, 3, QSGGeometry::FloatType),
    };
    static const QSGGeometry::AttributeSet set{3, sizeof(Vertex), fields};
    return set;
}

class SweepShader final : public QSGMaterialShader
{
public:
    SweepShader()
    {
        setShaderFileName(
            VertexStage,
            QStringLiteral(":/qt/qml/EchoMusic/Controls/shaders/skeleton-sweep.vert.qsb"));
        setShaderFileName(
            FragmentStage,
            QStringLiteral(":/qt/qml/EchoMusic/Controls/shaders/skeleton-sweep.frag.qsb"));
    }
    bool updateUniformData(RenderState &, QSGMaterial *, QSGMaterial *) override;
};

class SweepMaterial final : public QSGMaterial
{
public:
    SweepMaterial()
    {
        setFlag(Blending);
    }
    float phase = 0;
    std::array<float, 4> color{};
    QSGMaterialType *type() const override
    {
        static QSGMaterialType type;
        return &type;
    }
    QSGMaterialShader *createShader(QSGRendererInterface::RenderMode) const override
    {
        return new SweepShader;
    }
};

bool SweepShader::updateUniformData(RenderState &state, QSGMaterial *material, QSGMaterial *)
{
    auto *sweep = static_cast<SweepMaterial *>(material);
    auto *data = state.uniformData()->data();
    const auto matrix = state.combinedMatrix();
    const float opacity = state.opacity();
    std::memcpy(data, matrix.constData(), 64);
    std::memcpy(data + 64, &opacity, 4);
    std::memcpy(data + 68, &sweep->phase, 4);
    std::memcpy(data + 80, sweep->color.data(), 16);
    return true;
}

class SweepNode final : public QSGGeometryNode
{
public:
    QSGGeometry mesh{attributes(), 0};
    SweepMaterial sweep;
    SweepNode()
    {
        mesh.setDrawingMode(QSGGeometry::DrawTriangles);
        setGeometry(&mesh);
        setMaterial(&sweep);
    }
};
} // namespace

EchoSkeletonSweep::EchoSkeletonSweep(QQuickItem *parent) : QQuickItem(parent)
{
    setFlag(ItemHasContents);
    connect(this, &EchoSkeletonSweep::appearanceChanged, this, &QQuickItem::update);
}

void EchoSkeletonSweep::track(QQuickItem *shape, qreal radius)
{
    if (!shape)
        return;
    if (!m_shapes.contains(shape))
        connect(shape, &QObject::destroyed, this, [this, shape] {
            m_shapes.remove(shape);
            update();
        });
    m_shapes.insert(shape, radius);
    update();
}

QSGNode *EchoSkeletonSweep::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
    if (m_shapes.isEmpty()) {
        delete old;
        return nullptr;
    }
    auto *node = old ? static_cast<SweepNode *>(old) : new SweepNode;
    const auto alpha = m_color.alphaF();
    node->sweep.color = {m_color.redF() * alpha, m_color.greenF() * alpha, m_color.blueF() * alpha,
                         alpha};
    node->sweep.phase = m_phase;
    node->markDirty(QSGNode::DirtyMaterial);

    // A layout pass can move an ancestor of a bone without changing its own
    // geometry. Read the settled coordinates at sync, and only upload vertices
    // when the layout actually changes. The ordinary tick updates uniforms only.
    auto &mesh = node->mesh;
    const int count = m_shapes.size() * 6;
    bool changed = mesh.vertexCount() != count;
    if (changed)
        mesh.allocate(count);
    auto *dst = static_cast<Vertex *>(mesh.vertexData());
    for (auto it = m_shapes.cbegin(); it != m_shapes.cend(); ++it) {
        auto *shape = it.key();
        const auto rect = shape->mapRectToItem(this, shape->boundingRect());
        const float x = rect.x(), y = rect.y(), w = rect.width(), h = rect.height(), r = it.value();
        const Vertex a{x, y, 0, 0, w, h, r}, b{x + w, y, 1, 0, w, h, r}, c{x, y + h, 0, 1, w, h, r},
            d{x + w, y + h, 1, 1, w, h, r};
        const Vertex vertices[]{a, b, c, c, b, d};
        if (changed || std::memcmp(dst, vertices, sizeof(vertices)) != 0) {
            std::memcpy(dst, vertices, sizeof(vertices));
            changed = true;
        }
        dst += 6;
    }
    if (changed)
        node->markDirty(QSGNode::DirtyGeometry);
    return node;
}
} // namespace EchoMusic
