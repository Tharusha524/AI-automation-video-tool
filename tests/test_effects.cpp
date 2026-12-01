// Effects and transitions: golden-image tests (exact, CPU rendering is
// deterministic), behaviour checks and speed measurements.
//
// To (re)create the reference images: set MF_UPDATE_GOLDEN=1 and run the
// tests once; a contact sheet is written to the temp folder for review.

#include "Effects.h"
#include "ImageOps.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QPainter>
#include <QPainterPath>
#include <QTemporaryDir>
#include <QTextStream>

#include <gtest/gtest.h>

#include <iostream>

using namespace mf;

namespace {
const QSize kSize(160, 90);

QImage pattern(bool alt = false)
{
    QImage im(kSize, QImage::Format_ARGB32_Premultiplied);
    QPainter p(&im);
    p.setRenderHint(QPainter::Antialiasing);
    QLinearGradient g(0, 0, kSize.width(), kSize.height());
    g.setColorAt(0, alt ? QColor(20, 120, 60) : QColor(30, 40, 90));
    g.setColorAt(1, alt ? QColor(200, 230, 80) : QColor(220, 90, 40));
    p.fillRect(im.rect(), g);
    p.setBrush(Qt::white);
    p.setPen(Qt::NoPen);
    p.drawEllipse(QPointF(alt ? 110 : 50, 45), 22, 22);
    const QColor bars[] = {Qt::red, Qt::green, Qt::blue, Qt::yellow};
    for (int i = 0; i < 4; ++i)
        p.fillRect(QRect(95 + i * 14, alt ? 60 : 10, 12, 22), bars[i]);
    return im;
}

QImage logoOnTransparent()
{
    QImage im(kSize, QImage::Format_ARGB32_Premultiplied);
    im.fill(Qt::transparent);
    QPainter p(&im);
    p.setRenderHint(QPainter::Antialiasing);
    p.setBrush(QColor(255, 255, 255));
    p.setPen(Qt::NoPen);
    p.drawRoundedRect(QRectF(40, 25, 80, 40), 8, 8);
    return im;
}

int maxDiff(const QImage& a, const QImage& b)
{
    if (a.size() != b.size())
        return 999;
    int m = 0;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x) {
            const QRgb p = a.pixel(x, y), q = b.pixel(x, y);
            m = std::max({m, std::abs(qRed(p) - qRed(q)), std::abs(qGreen(p) - qGreen(q)),
                          std::abs(qBlue(p) - qBlue(q)), std::abs(qAlpha(p) - qAlpha(q))});
        }
    return m;
}

bool updating() { return qEnvironmentVariableIntValue("MF_UPDATE_GOLDEN") == 1; }

QVector<QImage>& sheet()
{
    static QVector<QImage> s;
    return s;
}

void checkGolden(const QString& name, const QImage& result)
{
    const QString file = QDir(QStringLiteral(MF_TEST_GOLDEN_DIR)).filePath(name + QStringLiteral(".png"));
    if (updating()) {
        QDir().mkpath(QStringLiteral(MF_TEST_GOLDEN_DIR));
        ASSERT_TRUE(result.save(file)) << file.toStdString();
        sheet().push_back(result);
        return;
    }
    QImage golden(file);
    ASSERT_FALSE(golden.isNull()) << "missing golden image " << file.toStdString()
                                  << " (run once with MF_UPDATE_GOLDEN=1, review, commit)";
    golden = golden.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const int diff = maxDiff(result.convertToFormat(QImage::Format_ARGB32_Premultiplied), golden);
    EXPECT_LE(diff, 2) << name.toStdString() << " differs from its golden image by " << diff << " levels";
}

ParamFn defaults(const EffectDef& d)
{
    return [&d](const QString& key) {
        for (const ParamDef& p : d.params)
            if (p.key == key)
                return p.def;
        return 0.0;
    };
}

QJsonObject defaultSettings(const EffectDef& d)
{
    QJsonObject s;
    for (const SettingDef& sd : d.settings)
        s[sd.key] = sd.def;
    return s;
}
} // namespace

TEST(Effects, GoldenImages)
{
    EffectContext ctx;
    ctx.timeSec = 0.5;
    ctx.frame = 3;
    for (const EffectDef& d : effectRegistry()) {
        if (d.id == QLatin1String("lut"))
            continue; // needs a file, tested separately
        const bool onAlpha = d.id == QLatin1String("shadow") || d.id == QLatin1String("glow");
        QImage im = onAlpha ? logoOnTransparent() : pattern();
        applyEffect(d.id, im, defaults(d), defaultSettings(d), ctx);
        checkGolden(QStringLiteral("fx_") + d.id, im);
    }
}

TEST(Transitions, GoldenImagesAndEndpoints)
{
    EffectContext ctx;
    ctx.frame = 7;
    const QImage a = pattern(false), b = pattern(true);
    for (const TransitionDef& t : transitionRegistry()) {
        checkGolden(QStringLiteral("tr_") + t.id, applyTransition(t.id, a, b, 0.5, Direction::Right, ctx));
        if (t.id == QLatin1String("glitch"))
            continue; // glitch jitters by design, even at the ends
        EXPECT_LE(maxDiff(applyTransition(t.id, a, b, 0.0, Direction::Right, ctx), a), 3) << t.id.toStdString() << " starts on A";
        EXPECT_LE(maxDiff(applyTransition(t.id, a, b, 1.0, Direction::Right, ctx), b), 3) << t.id.toStdString() << " ends on B";
    }
    // From "nothing" (a transparent A) the incoming clip fades in over what's below.
    const QImage fade = applyTransition("dissolve", QImage(), b, 0.5, Direction::Right, ctx);
    EXPECT_NEAR(qAlpha(fade.pixel(5, 5)), 128, 2);

    if (updating() && !sheet().isEmpty()) {
        // Contact sheet for visual review.
        const int cols = 6;
        const int rows = int((sheet().size() + cols - 1) / cols);
        QImage s(cols * kSize.width(), rows * kSize.height(), QImage::Format_ARGB32_Premultiplied);
        s.fill(QColor(255, 0, 255));
        QPainter p(&s);
        for (int i = 0; i < sheet().size(); ++i)
            p.drawImage((i % cols) * kSize.width(), (i / cols) * kSize.height(), sheet()[i]);
        p.end();
        s.save(QDir::temp().filePath("golden_sheet.png"));
    }
}

TEST(Effects, NeutralSettingsChangeNothing)
{
    const EffectDef* colour = findEffect("colour");
    ASSERT_TRUE(colour);
    QImage im = pattern();
    applyEffect("colour", im, defaults(*colour), {}, {});
    EXPECT_LE(maxDiff(im, pattern()), 1);

    QImage b = pattern();
    img::blur(b, 0);
    EXPECT_EQ(maxDiff(b, pattern()), 0);
}

TEST(Effects, BehaviourChecks)
{
    // Saturation 0 -> grey
    QImage im = pattern();
    applyEffect("colour", im, [](const QString& k) { return k == "saturation" ? 0.0 : k == "gamma" ? 1.0 : 0.0; }, {}, {});
    const QRgb px = im.pixel(100, 20);
    EXPECT_LE(std::abs(qRed(px) - qGreen(px)), 1);
    EXPECT_LE(std::abs(qGreen(px) - qBlue(px)), 1);

    // Vignette: corner darker than centre
    QImage flat(kSize, QImage::Format_ARGB32_Premultiplied);
    flat.fill(QColor(200, 200, 200));
    applyEffect("vignette", flat, defaults(*findEffect("vignette")), {}, {});
    EXPECT_LT(qGray(flat.pixel(1, 1)), qGray(flat.pixel(80, 45)) - 40);

    // Blur keeps the average colour
    QImage blurred = pattern();
    img::blur(blurred, 8);
    auto avg = [](const QImage& i) {
        double s = 0;
        for (int y = 0; y < i.height(); ++y)
            for (int x = 0; x < i.width(); ++x)
                s += qGray(i.pixel(x, y));
        return s / (i.width() * i.height());
    };
    EXPECT_NEAR(avg(blurred), avg(pattern()), 3.0);

    // Grain is animated: different frames, different noise
    QImage g1 = pattern(), g2 = pattern();
    EffectContext c1, c2;
    c1.frame = 1;
    c2.frame = 2;
    applyEffect("grain", g1, defaults(*findEffect("grain")), {}, c1);
    applyEffect("grain", g2, defaults(*findEffect("grain")), {}, c2);
    EXPECT_GT(maxDiff(g1, g2), 5);
}

TEST(Effects, CubeLut)
{
    QTemporaryDir dir;
    // Identity LUT (size 2) and an "invert" LUT.
    auto writeLut = [&](const QString& name, bool invert) {
        const QString path = QDir(dir.path()).filePath(name);
        QFile f(path);
        f.open(QIODevice::WriteOnly | QIODevice::Text);
        QTextStream ts(&f);
        ts << "TITLE \"test\"\nLUT_3D_SIZE 2\n";
        for (int b = 0; b < 2; ++b)
            for (int g = 0; g < 2; ++g)
                for (int r = 0; r < 2; ++r)
                    ts << (invert ? 1 - r : r) << ' ' << (invert ? 1 - g : g) << ' ' << (invert ? 1 - b : b) << '\n';
        return path;
    };
    auto run = [&](const QString& path) {
        QImage im = pattern();
        QJsonObject s;
        s["file"] = path;
        applyEffect("lut", im, [](const QString&) { return 100.0; }, s, {});
        return im;
    };
    EXPECT_LE(maxDiff(run(writeLut("id.cube", false)), pattern()), 1);
    const QImage inv = run(writeLut("inv.cube", true));
    const QRgb o = pattern().pixel(30, 70), n = inv.pixel(30, 70);
    EXPECT_NEAR(qRed(n), 255 - qRed(o), 2);
    EXPECT_EQ(maxDiff(run(QDir(dir.path()).filePath("missing.cube")), pattern()), 0) << "bad file = no change";
    int size = 0;
    QVector<float> data;
    QString err;
    EXPECT_FALSE(loadCubeLut(QDir(dir.path()).filePath("missing.cube"), &size, &data, &err));
    EXPECT_FALSE(err.isEmpty());
}

TEST(Effects, SpeedAtPreviewAndFullHd)
{
    for (QSize s : {QSize(960, 540), QSize(1920, 1080)}) {
        QImage base = pattern().scaled(s, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                          .convertToFormat(QImage::Format_ARGB32_Premultiplied);
        for (const char* id : {"blur", "glow", "colour", "vignette", "grain", "rays"}) {
            const EffectDef* d = findEffect(id);
            QImage im = base;
            EffectContext c;
            c.scale = s.width() / 1920.0;
            QElapsedTimer t;
            t.start();
            const int runs = 5;
            for (int i = 0; i < runs; ++i) {
                im = base;
                applyEffect(id, im, defaults(*d), {}, c);
            }
            std::cout << "[ perf ] " << id << " at " << s.width() << "x" << s.height() << ": "
                      << double(t.nsecsElapsed()) / 1e6 / runs << " ms\n";
        }
    }
    SUCCEED();
}
