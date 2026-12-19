#pragma once

#include "windows.h"

#include <QFontDatabase>
#include <QFontMetricsF>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QRegion>

#include <algorithm>
#include <cstring>

constexpr auto PixelFormat32bppPARGB = QImage::Format_ARGB32_Premultiplied;
constexpr auto PixelFormat32bppARGB = QImage::Format_ARGB32;
constexpr auto PixelFormat32bppRGB = QImage::Format_RGB32;

namespace Gdiplus {

using REAL = float;
enum Status { Ok, GenericError };
enum Unit { UnitPixel };
enum LinearGradientMode { LinearGradientModeVertical, LinearGradientModeForwardDiagonal };
enum WrapMode { WrapModeTileFlipXY, WrapModeClamp };
enum MatrixOrder { MatrixOrderAppend };
enum FillMode { FillModeAlternate, FillModeWinding };
enum CombineMode { CombineModeReplace, CombineModeIntersect };
enum SmoothingMode { SmoothingModeAntiAlias };
enum TextRenderingHint { TextRenderingHintClearTypeGridFit };
enum FlushIntention { FlushIntentionSync };
enum InterpolationMode { InterpolationModeHighQualityBicubic, InterpolationModeNearestNeighbor };
enum PixelOffsetMode { PixelOffsetModeHalf, PixelOffsetModeHighQuality };
enum ImageLockMode { ImageLockModeRead, ImageLockModeWrite };
enum LineCap { LineCapRound };
enum LineJoin { LineJoinRound };
enum FontStyle { FontStyleRegular, FontStyleBold };
enum StringAlignment { StringAlignmentNear, StringAlignmentCenter, StringAlignmentFar };
enum StringTrimming { StringTrimmingEllipsisCharacter, StringTrimmingEllipsisWord };
enum StringFormatFlags { StringFormatFlagsNoWrap = 1, StringFormatFlagsLineLimit = 2,
                         StringFormatFlagsMeasureTrailingSpaces = 4 };
using GraphicsState = int;
using Matrix = QTransform;

struct GdiplusStartupInput {};
inline Status GdiplusStartup(ULONG_PTR* token, GdiplusStartupInput*, void*) { *token = 0; return Ok; }
inline void GdiplusShutdown(ULONG_PTR) {}

template<class T> struct BasicPoint {
    T X = 0, Y = 0;
    operator QPointF() const { return {qreal(X), qreal(Y)}; }
};
using Point = BasicPoint<INT>;
using PointF = BasicPoint<REAL>;

template<class T> struct BasicRect {
    T X = 0, Y = 0, Width = 0, Height = 0;
    T GetRight() const { return X + Width; }
    T GetBottom() const { return Y + Height; }
    operator QRectF() const { return {qreal(X), qreal(Y), qreal(Width), qreal(Height)}; }
};
using Rect = BasicRect<INT>;
using RectF = BasicRect<REAL>;

struct Color : QColor {
    Color() = default;
    Color(int r, int g, int b) : QColor(r, g, b) {}
    Color(int a, int r, int g, int b) : QColor(r, g, b, a) {}
    int GetA() const { return alpha(); }
    int GetR() const { return red(); }
    int GetG() const { return green(); }
    int GetB() const { return blue(); }
};

struct ImageCodecInfo { const wchar_t* MimeType; CLSID Clsid; };
inline Status GetImageEncodersSize(UINT* count, UINT* bytes)
{
    *count = 1;
    *bytes = sizeof(ImageCodecInfo);
    return Ok;
}
inline Status GetImageEncoders(UINT, UINT, ImageCodecInfo* info)
{
    *info = {L"image/png", {}};
    return Ok;
}

struct BitmapData { void* Scan0; qsizetype Stride; };

class Image {
public:
    Image() = default;
    virtual ~Image() = default;
    explicit Image(const wchar_t* file)
        : pixels(QImage(QString::fromWCharArray(file)).convertToFormat(PixelFormat32bppPARGB)) {}
    static Image* FromFile(const wchar_t* file) { return new Image(file); }
    Status GetLastStatus() const { return pixels.isNull() ? GenericError : Ok; }
    UINT GetWidth() const { return pixels.width(); }
    UINT GetHeight() const { return pixels.height(); }
    QImage pixels;
};

class Bitmap : public Image {
public:
    using Image::Image;
    Bitmap(const Bitmap&) = delete;
    Bitmap& operator=(const Bitmap&) = delete;
    Bitmap(INT w, INT h, QImage::Format format)
    {
        pixels = QImage(w, h, format);
        pixels.fill(Qt::transparent);
    }
    Bitmap(INT w, INT h, INT stride, QImage::Format format, BYTE* scan0)
    {
        // The colour wheel supplies read-only pixels. The other buffers are render targets.
        if (format == PixelFormat32bppARGB) {
            pixels = QImage(static_cast<const BYTE*>(scan0), w, h, stride, format);
            return;
        }
        pixels = QImage(w, h, format);
        pixels.fill(Qt::transparent);
        target = scan0;
        targetStride = stride;
    }
    ~Bitmap() override
    {
        if (!target)
            return;
        const int rowBytes = std::min<int>(pixels.bytesPerLine(), std::abs(targetStride));
        for (int y = 0; y < pixels.height(); ++y)
            std::memcpy(target + qsizetype(y) * targetStride, pixels.constScanLine(y), rowBytes);
    }
    Status GetPixel(INT x, INT y, Color* out) const
    {
        if (!pixels.valid(x, y))
            return GenericError;
        static_cast<QColor&>(*out) = pixels.pixelColor(x, y);
        return Ok;
    }
    Status Save(const wchar_t* file, const CLSID*, void*) const
    {
        return pixels.save(QString::fromWCharArray(file), "PNG") ? Ok : GenericError;
    }
    Status LockBits(const Rect* r, ImageLockMode mode, QImage::Format format, BitmapData* out)
    {
        if (pixels.format() != format || !pixels.rect().contains(QRect(r->X, r->Y, r->Width, r->Height)))
            return GenericError;
        out->Stride = pixels.bytesPerLine();
        auto* row = mode == ImageLockModeWrite ? pixels.scanLine(r->Y)
                                             : const_cast<BYTE*>(pixels.constScanLine(r->Y));
        out->Scan0 = row + r->X * 4;
        return Ok;
    }
    Status UnlockBits(BitmapData*) { return Ok; }
private:
    BYTE* target = nullptr;
    INT targetStride = 0;
};

struct Brush {
    explicit Brush(QBrush brush) : value(std::move(brush)) {}
    QBrush value;
};
struct SolidBrush : Brush {
    explicit SolidBrush(Color color) : Brush(QBrush(color)) {}
};
struct TextureBrush : Brush {
    TextureBrush(const Bitmap* bitmap, WrapMode) : Brush(QBrush(bitmap->pixels)) {}
    void ScaleTransform(REAL x, REAL y, MatrixOrder) { value.setTransform(value.transform() * QTransform::fromScale(x, y)); }
    void TranslateTransform(REAL x, REAL y, MatrixOrder) { value.setTransform(value.transform() * QTransform::fromTranslate(x, y)); }
};
struct LinearGradientBrush : Brush {
    LinearGradientBrush(QPointF a, QPointF b, Color start, Color end) : Brush(QBrush())
    {
        QLinearGradient gradient(a, b);
        gradient.setColorAt(0, start);
        gradient.setColorAt(1, end);
        value = QBrush(gradient);
    }
    LinearGradientBrush(RectF r, Color a, Color b, LinearGradientMode mode)
        : LinearGradientBrush(QPointF(r.X, r.Y),
                              QPointF(mode == LinearGradientModeVertical ? r.X : r.GetRight(), r.GetBottom()), a, b) {}
    void SetInterpolationColors(const Color* colors, const REAL* positions, int count)
    {
        QLinearGradient gradient = *static_cast<const QLinearGradient*>(value.gradient());
        QGradientStops stops;
        for (int i = 0; i < count; ++i)
            stops.append({positions[i], colors[i]});
        gradient.setStops(stops);
        value = QBrush(gradient);
    }
    void SetWrapMode(WrapMode) {}
};

struct Pen {
    explicit Pen(Color color, REAL width = 1) : value(QBrush(color), width, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin) {}
    void SetStartCap(LineCap) { value.setCapStyle(Qt::RoundCap); }
    void SetEndCap(LineCap) { value.setCapStyle(Qt::RoundCap); }
    void SetLineJoin(LineJoin) { value.setJoinStyle(Qt::RoundJoin); }
    QPen value;
};

template<class T>
QPolygonF Polygon(const BasicPoint<T>* points, int count)
{
    QPolygonF result;
    result.reserve(count);
    for (int i = 0; i < count; ++i)
        result.append(points[i]);
    return result;
}

class GraphicsPath {
public:
    explicit GraphicsPath(FillMode mode = FillModeWinding)
    {
        value.setFillRule(mode == FillModeAlternate ? Qt::OddEvenFill : Qt::WindingFill);
    }
    void AddRectangle(RectF box) { value.addRect(box); newFigure = true; }
    template<class T>
    void AddPolygon(const BasicPoint<T>* points, int count)
    {
        value.addPolygon(Polygon(points, count));
        CloseFigure();
    }
    void AddArc(REAL x, REAL y, REAL w, REAL h, REAL start, REAL sweep)
    {
        QRectF box(x, y, w, h);
        if (newFigure)
            value.arcMoveTo(box, -start);
        value.arcTo(box, -start, -sweep);
        newFigure = false;
    }
    void AddLine(REAL x, REAL y, REAL x2, REAL y2) { Connect(x, y); value.lineTo(x2, y2); }
    void AddBezier(REAL x, REAL y, REAL x1, REAL y1, REAL x2, REAL y2, REAL x3, REAL y3)
    {
        Connect(x, y);
        value.cubicTo(x1, y1, x2, y2, x3, y3);
    }
    void CloseFigure() { value.closeSubpath(); newFigure = true; }
    void Transform(const Matrix* matrix) { value = matrix->map(value); }
    QPainterPath value;
private:
    void Connect(REAL x, REAL y)
    {
        if (newFigure)
            value.moveTo(x, y);
        else if (value.currentPosition() != QPointF(x, y))
            value.lineTo(x, y);
        newFigure = false;
    }
    bool newFigure = true;
};

struct FontFamily {
    FontFamily() = default;
    explicit FontFamily(const wchar_t* name) : name(QString::fromWCharArray(name)) {}
    QString name;
};
struct PrivateFontCollection {
    Status AddFontFile(const wchar_t* path)
    {
        auto native = QString::fromWCharArray(path);
        native.replace(QChar(0x5c), QChar('/'));
        int id = QFontDatabase::addApplicationFont(native);
        const auto families = QFontDatabase::applicationFontFamilies(id);
        if (families.isEmpty())
            return GenericError;
        name = families.first();
        return Ok;
    }
    Status GetFamilies(int, FontFamily* family, INT* count) const
    {
        family->name = name;
        *count = 1;
        return Ok;
    }
    QString name;
};
struct Font {
    Font(const FontFamily* family, REAL size, FontStyle style, Unit) : value(family->name)
    {
        value.setPixelSize(qRound(size));
        value.setBold(style == FontStyleBold);
    }
    QFont value;
};
struct StringFormat {
    explicit StringFormat(int flags = 0) : flags(flags) {}
    explicit StringFormat(const StringFormat* other) : StringFormat(*other) {}
    static const StringFormat* GenericTypographic() { static const StringFormat format; return &format; }
    StringFormat* Clone() const { return new StringFormat(*this); }
    void SetFormatFlags(int value) { flags = value; }
    int GetFormatFlags() const { return flags; }
    void SetTrimming(StringTrimming) { elide = true; }
    void SetAlignment(StringAlignment value) { horizontal = value; }
    void SetLineAlignment(StringAlignment value) { vertical = value; }
    int TextFlags() const
    {
        const int align = horizontal == StringAlignmentNear ? Qt::AlignLeft :
                          horizontal == StringAlignmentCenter ? Qt::AlignHCenter : Qt::AlignRight;
        const int line = vertical == StringAlignmentNear ? Qt::AlignTop :
                         vertical == StringAlignmentCenter ? Qt::AlignVCenter : Qt::AlignBottom;
        const int wrap = flags & StringFormatFlagsNoWrap ? Qt::TextSingleLine : Qt::TextWordWrap;
        return align | line | wrap;
    }
    int flags;
    bool elide = false;
    StringAlignment horizontal = StringAlignmentNear, vertical = StringAlignmentNear;
};

class Graphics {
public:
    explicit Graphics(QImage* image) : p(image) { SetInterpolationMode(interpolation); }
    explicit Graphics(Bitmap* image) : Graphics(&image->pixels) {}
    void Clear(Color color)
    {
        p.save();
        p.setCompositionMode(QPainter::CompositionMode_Source);
        p.fillRect(p.viewport(), color);
        p.restore();
    }
    GraphicsState Save() { p.save(); return ++depth; }
    void Restore(GraphicsState state)
    {
        while (depth >= state) {
            p.restore();
            --depth;
        }
    }
    void ResetClip() { p.setClipping(false); }
    void ExcludeClip(const RECT& bounds)
    {
        const QRect rect(bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top);
        p.setClipRegion(QRegion(p.viewport()).subtracted(QRegion(rect)),
                        p.hasClipping() ? Qt::IntersectClip : Qt::ReplaceClip);
    }
    void SetClip(RectF box, CombineMode mode = CombineModeReplace)
    {
        p.setClipRect(box, mode == CombineModeIntersect ? Qt::IntersectClip : Qt::ReplaceClip);
    }
    void SetClip(const GraphicsPath* path, CombineMode mode = CombineModeReplace)
    {
        p.setClipPath(path->value, mode == CombineModeIntersect ? Qt::IntersectClip : Qt::ReplaceClip);
    }
    void SetSmoothingMode(SmoothingMode) { p.setRenderHint(QPainter::Antialiasing); }
    void SetTextRenderingHint(TextRenderingHint) { p.setRenderHint(QPainter::TextAntialiasing); }
    void SetInterpolationMode(InterpolationMode mode)
    {
        interpolation = mode;
        p.setRenderHint(QPainter::SmoothPixmapTransform, mode != InterpolationModeNearestNeighbor);
    }
    InterpolationMode GetInterpolationMode() const { return interpolation; }
    void SetPixelOffsetMode(PixelOffsetMode mode) { offset = mode; }
    PixelOffsetMode GetPixelOffsetMode() const { return offset; }
    void FillRectangle(const Brush* brush, RectF box) { p.fillRect(box, brush->value); }
    void FillRectangle(const Brush* brush, REAL x, REAL y, REAL w, REAL h) { FillRectangle(brush, {x, y, w, h}); }
    void FillPath(const Brush* brush, const GraphicsPath* path) { p.fillPath(path->value, brush->value); }
    void FillEllipse(const Brush* brush, RectF box)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(brush->value);
        p.drawEllipse(QRectF(box));
    }
    void FillEllipse(const Brush* brush, REAL x, REAL y, REAL w, REAL h) { FillEllipse(brush, {x, y, w, h}); }
    void FillPolygon(const Brush* brush, const PointF* points, INT count)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(brush->value);
        p.drawPolygon(Polygon(points, count));
    }
    void DrawPath(const Pen* pen, const GraphicsPath* path) { p.strokePath(path->value, pen->value); }
    void DrawEllipse(const Pen* pen, REAL x, REAL y, REAL w, REAL h)
    {
        Stroke(pen);
        p.drawEllipse(QRectF(x, y, w, h));
    }
    void DrawArc(const Pen* pen, REAL x, REAL y, REAL w, REAL h, REAL a, REAL sweep)
    {
        Stroke(pen);
        p.drawArc(QRectF(x, y, w, h), qRound(-16 * a), qRound(-16 * sweep));
    }
    void DrawLine(const Pen* pen, REAL x, REAL y, REAL x2, REAL y2)
    {
        Stroke(pen);
        p.drawLine(QPointF(x, y), QPointF(x2, y2));
    }
    void DrawLines(const Pen* pen, const PointF* points, INT count)
    {
        Stroke(pen);
        p.drawPolyline(Polygon(points, count));
    }
    void DrawPolygon(const Pen* pen, const PointF* points, INT count)
    {
        Stroke(pen);
        p.drawPolygon(Polygon(points, count));
    }
    void DrawImage(const Image* image, RectF target) { p.drawImage(QRectF(target), image->pixels); }
    void DrawBottomUpRgb(const RECT& bounds, const std::uint32_t* pixels, int width, int height)
    {
        const QImage image(reinterpret_cast<const uchar*>(pixels), width, height, QImage::Format_RGB32);
        const QRect rect(bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top);
        p.drawImage(rect, image.mirrored(false, true));
    }
    void DrawImage(const Image* image, RectF target, REAL x, REAL y, REAL w, REAL h, Unit)
    {
        p.drawImage(QRectF(target), image->pixels, QRectF(x, y, w, h));
    }
    void DrawImage(const Image* image, Rect target, INT x, INT y, INT w, INT h, Unit unit)
    {
        DrawImage(image, RectF(REAL(target.X), REAL(target.Y), REAL(target.Width), REAL(target.Height)),
                  REAL(x), REAL(y), REAL(w), REAL(h), unit);
    }
    void DrawString(const wchar_t* text, INT size, const Font* font, RectF box, const StringFormat* format, const Brush* brush)
    {
        p.setFont(font->value);
        p.setPen(QPen(brush->value, 1));
        QString value = QString::fromWCharArray(text, size);
        const int textFlags = format ? format->TextFlags() : Qt::TextWordWrap;
        if (format && format->elide && (format->flags & StringFormatFlagsNoWrap))
            value = QFontMetricsF(font->value).elidedText(value, Qt::ElideRight, box.Width);
        p.drawText(QRectF(box), textFlags, value);
    }
    void MeasureString(const wchar_t* text, INT size, const Font* font, PointF origin, const StringFormat*, RectF* out)
    {
        const QFontMetricsF metrics(font->value);
        *out = {origin.X, origin.Y, REAL(metrics.horizontalAdvance(QString::fromWCharArray(text, size))), REAL(metrics.height())};
    }
    void MeasureString(const wchar_t* text, INT size, const Font* font, PointF origin, RectF* out)
    {
        MeasureString(text, size, font, origin, nullptr, out);
    }
    void MeasureString(const wchar_t* text, INT size, const Font* font, RectF box, const StringFormat* format, RectF* out)
    {
        const QFontMetricsF metrics(font->value);
        const int textFlags = format ? format->TextFlags() : Qt::TextWordWrap;
        const QRectF bounds = metrics.boundingRect(QRectF(box.X, box.Y, box.Width, box.Height > 0 ? box.Height : 100000),
                                                   textFlags, QString::fromWCharArray(text, size));
        *out = {REAL(bounds.x()), REAL(bounds.y()), REAL(bounds.width()), REAL(bounds.height())};
    }
private:
    void Stroke(const Pen* pen) { p.setBrush(Qt::NoBrush); p.setPen(pen->value); }
    QPainter p;
    GraphicsState depth = 0;
    InterpolationMode interpolation = InterpolationModeHighQualityBicubic;
    PixelOffsetMode offset = PixelOffsetModeHighQuality;
};
}
