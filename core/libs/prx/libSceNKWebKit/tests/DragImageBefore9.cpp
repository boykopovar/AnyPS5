#include "prx/libcairo/include/Context.hpp"
#include "prx/libcairo/include/Path.hpp"
#include "prx/libcairo/include/Surface.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/DragImageBefore9.hpp"
#include "prx/libSceNKWebKit/tests/CountedImage.hpp"
#include "prx/libSceNKWebKit/tests/CutGuest.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <new>
#include <stdexcept>

using Object = NKWebKit::WebCoreAbi::DragImage;
using NKWebKit::WebCoreAbi::Image;
using NKWebKit::WebCoreAbi::PathElement;
using NKWebKit::WebCoreAbi::PathElementType;
using NKWebKit::WebCoreAbi::TextIndicatorPresentationTransition;
using WebCore::FloatPoint;

struct Form610 {
    using DragImage = NKWebKit::WebCoreAbi::DragImage610;
    using FloatRect = WebCore::FloatRect;
    using FloatSize = WebCore::FloatSize;
    static constexpr std::size_t Size = 168;
    static constexpr bool CopiesCapacity = true;
    static constexpr std::uint64_t OutOfLine = 0;
    static constexpr std::uint64_t InvalidColor = 1;
    static constexpr std::uint64_t Colors[] = {0x9ABCDEF000000003, 0x1122334400000007};
};

struct Form613 {
    using DragImage = NKWebKit::WebCoreAbi::DragImage613;
    using FloatRect = WebCore::FloatRect613;
    using FloatSize = WebCore::FloatSize613;
    static constexpr std::size_t Size = 184;
    static constexpr bool CopiesCapacity = false;
    static constexpr std::uint64_t OutOfLine = 1ULL << 51;
    static constexpr std::uint64_t InvalidColor = 0;
    static constexpr std::uint64_t Colors[] = {0x123456789ABCDEF0, 0x1105000011223344};
};

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "DragImageBefore9 check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

template <typename Action>
static bool ThrowsInvalidArgument(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

template <typename Action>
static bool ThrowsNotImplemented(Action action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

template <typename Action>
static bool IsGuestFault(Action action) {
    try {
        action();
    } catch (const GuestFaultError&) {
        return true;
    }
    return false;
}

struct SurfaceFlag {
    int destroyed{0};
};

static void APS5_VABI DestroySurfaceFlag(void* data) {
    static_cast<SurfaceFlag*>(data)->destroyed += 1;
}

static constexpr int Argb32Format = 0;
static const CairoUserDataKey SurfaceKey{0};

static CairoSurface* TrackedSurface(SurfaceFlag& flag) {
    CairoSurface* surface = cairo_image_surface_create(Argb32Format, 2, 2);
    Require(surface != nullptr);
    Require(cairo_surface_status(surface) == 0);
    Require(cairo_surface_set_user_data(surface, &SurfaceKey, &flag, DestroySurfaceFlag) == 0);
    return surface;
}

static CairoContext* TrackedContext(SurfaceFlag& flag) {
    CairoSurface* const surface = TrackedSurface(flag);
    CairoContext* const context = cairo_create(surface);
    cairo_surface_destroy(surface);
    Require(flag.destroyed == 0);
    return context;
}

struct StoredColor {
    std::uint32_t refCount;
    float components[4];
    std::uint8_t colorSpace;
};

static StoredColor* NewComponents(std::uint32_t refCount, float red) {
    return new (_ZN3WTF10fastMallocEm(sizeof(StoredColor))) StoredColor{refCount, {red, 0.5f, 0.75f, 1.0f}, 0};
}

template<typename TForm>
struct Tests {
    using DragImage = typename TForm::DragImage;
    using FloatRect = typename TForm::FloatRect;
    using FloatSize = typename TForm::FloatSize;
    using TextIndicatorData = decltype(decltype(DragImage::m_indicatorData)::value);
    using Path = decltype(decltype(DragImage::m_visiblePath)::value);
    static_assert(sizeof(DragImage) == TForm::Size);

    static void Construct1(DragImage* self) { _ZN7WebCore9DragImageC1Ev(reinterpret_cast<Object*>(self)); }
    static void Construct2(DragImage* self) { _ZN7WebCore9DragImageC2Ev(reinterpret_cast<Object*>(self)); }
    static void Move1(DragImage* self, DragImage* other) { _ZN7WebCore9DragImageC1EOS0_(reinterpret_cast<Object*>(self), reinterpret_cast<Object*>(other)); }
    static void Move2(DragImage* self, DragImage* other) { _ZN7WebCore9DragImageC2EOS0_(reinterpret_cast<Object*>(self), reinterpret_cast<Object*>(other)); }
    static void Destroy1(DragImage* self) { _ZN7WebCore9DragImageD1Ev(reinterpret_cast<Object*>(self)); }
    static void Destroy2(DragImage* self) { _ZN7WebCore9DragImageD2Ev(reinterpret_cast<Object*>(self)); }
    static DragImage& Assign(DragImage* self, DragImage* other) {
        return reinterpret_cast<DragImage&>(_ZN7WebCore9DragImageaSEOS0_(reinterpret_cast<Object*>(self), reinterpret_cast<Object*>(other)));
    }

    static void FillPath(DragImage& image, CairoContext* context, float x) {
        auto& path = image.m_visiblePath.value;
        image.m_visiblePath.engaged = true;
        cairo_translate(context, 10.0, 20.0);
        cairo_move_to(context, x, 4.0);
        path.context = context;
        path.elements.emplace().Append(PathElement{{FloatPoint{x, 4.0f}}, PathElementType::LineTo});
    }

    static bool HasElement(const Path& path, float x) {
        const auto& elements = path.elements;
        return elements && elements->Size() == 1 && (*elements)[0].type == PathElementType::LineTo && (*elements)[0].points[0].m_x == x;
    }

    static bool HasContextPoint(const Path& path, double x) {
        if (!path.context) return false;
        double userX = 0;
        double userY = 0;
        cairo_get_current_point(path.context, &userX, &userY);
        double deviceX = userX;
        double deviceY = userY;
        cairo_user_to_device(path.context, &deviceX, &deviceY);
        return userX == x && userY == 4.0 && deviceX == x + 10.0 && deviceY == 24.0;
    }

    static bool HasPath(const DragImage& image, float x) {
        return image.m_visiblePath.engaged && HasContextPoint(image.m_visiblePath.value, x) && HasElement(image.m_visiblePath.value, x);
    }

    static void ConstructDefaultStorage(unsigned char* storage) {
        std::memset(storage, 0xAB, sizeof(DragImage));
    }

    static void Engage(DragImage& image) {
        image.m_indicatorData.engaged = true;
        image.m_indicatorData.value.estimatedBackgroundColor.m_colorAndFlags = TForm::InvalidColor;
    }

    static void FillIndicatorData(TextIndicatorData& data) {
        data.selectionRectInRootViewCoordinates = FloatRect{FloatPoint{1.0f, 2.0f}, FloatSize{3.0f, 4.0f}};
        data.textBoundingRectInRootViewCoordinates = FloatRect{FloatPoint{5.0f, 6.0f}, FloatSize{7.0f, 8.0f}};
        data.contentImageWithoutSelectionRectInRootViewCoordinates = FloatRect{FloatPoint{9.0f, 10.0f}, FloatSize{11.0f, 12.0f}};
        data.textRectsInBoundingRectCoordinates.append(FloatRect{FloatPoint{13.0f, 14.0f}, FloatSize{15.0f, 16.0f}});
        data.textRectsInBoundingRectCoordinates.append(FloatRect{FloatPoint{17.0f, 18.0f}, FloatSize{19.0f, 20.0f}});
        data.contentImageScaleFactor = 2.5f;
        data.estimatedBackgroundColor.m_colorAndFlags = TForm::Colors[0];
        data.presentationTransition = TextIndicatorPresentationTransition::FadeIn;
        data.options.storage = 0x0007;
    }

    static void DefaultConstructsEmpty() {
        for (auto construct : {&Construct1, &Construct2}) {
            alignas(DragImage) unsigned char storage[sizeof(DragImage)];
            ConstructDefaultStorage(storage);
            auto* image = reinterpret_cast<DragImage*>(storage);
            construct(image);
            Require(image->m_dragImageRef.ptr == nullptr);
            Require(!image->m_indicatorData.engaged);
            Require(!image->m_visiblePath.engaged);
            Destroy2(image);
        }
        alignas(DragImage) unsigned char storage[sizeof(DragImage)];
        ConstructDefaultStorage(storage);
        auto* image = reinterpret_cast<DragImage*>(storage);
        Construct2(image);
        Destroy1(image);
        Require(ThrowsInvalidArgument([] { Construct1(nullptr); }));
        Require(ThrowsInvalidArgument([] { Construct2(nullptr); }));
        Require(ThrowsInvalidArgument([] { Destroy1(nullptr); }));
        Require(ThrowsInvalidArgument([] { Destroy2(nullptr); }));
    }

    static void MovesEmptyState() {
        for (auto moveConstruct : {&Move1, &Move2}) {
            alignas(DragImage) unsigned char storage[sizeof(DragImage)];
            ConstructDefaultStorage(storage);
            auto* target = reinterpret_cast<DragImage*>(storage);
            DragImage source;
            Construct2(&source);
            moveConstruct(target, &source);
            Require(target->m_dragImageRef.ptr == nullptr);
            Require(!target->m_indicatorData.engaged && !target->m_visiblePath.engaged);
            Require(!source.m_indicatorData.engaged && !source.m_visiblePath.engaged);
            Destroy2(target);
            Destroy2(&source);
        }
        DragImage target;
        DragImage source;
        Construct2(&target);
        Construct2(&source);
        Require(&Assign(&target, &source) == &target);
        Require(target.m_dragImageRef.ptr == nullptr && !target.m_indicatorData.engaged && !target.m_visiblePath.engaged);
        Require(ThrowsInvalidArgument([&] { Move1(nullptr, &source); }));
        Require(ThrowsInvalidArgument([&] { Move2(nullptr, &source); }));
        Require(ThrowsInvalidArgument([&] { Move1(&target, nullptr); }));
        Require(ThrowsInvalidArgument([&] { Move2(&target, nullptr); }));
        Require(ThrowsInvalidArgument([&] { Assign(nullptr, &source); }));
        Destroy2(&target);
        Destroy2(&source);
    }

    static void MovesSurfaceBetweenImages() {
        SurfaceFlag flag;
        CairoSurface* surface = TrackedSurface(flag);
        cairo_surface_reference(surface);
        DragImage source;
        DragImage target;
        Construct2(&source);
        Construct2(&target);
        source.m_dragImageRef.ptr = surface;
        Move1(&target, &source);
        Require(target.m_dragImageRef.ptr == surface);
        Require(source.m_dragImageRef.ptr == nullptr);
        Destroy2(&target);
        Require(flag.destroyed == 0);
        Destroy2(&source);
        cairo_surface_destroy(surface);
        Require(flag.destroyed == 1);

        SurfaceFlag assignedFlag;
        CairoSurface* assigned = TrackedSurface(assignedFlag);
        cairo_surface_reference(assigned);
        DragImage empty;
        DragImage holder;
        Construct2(&empty);
        Construct2(&holder);
        holder.m_dragImageRef.ptr = assigned;
        Require(&Assign(&empty, &holder) == &empty);
        Require(empty.m_dragImageRef.ptr == assigned && holder.m_dragImageRef.ptr == nullptr);
        Destroy2(&empty);
        Require(assignedFlag.destroyed == 0);
        Destroy2(&holder);
        cairo_surface_destroy(assigned);
        Require(assignedFlag.destroyed == 1);

        SurfaceFlag oldFlag;
        SurfaceFlag replacementFlag;
        CairoSurface* old = TrackedSurface(oldFlag);
        CairoSurface* replacement = TrackedSurface(replacementFlag);
        cairo_surface_reference(replacement);
        DragImage occupied;
        DragImage donor;
        Construct2(&occupied);
        Construct2(&donor);
        occupied.m_dragImageRef.ptr = old;
        donor.m_dragImageRef.ptr = replacement;
        Assign(&occupied, &donor);
        Require(occupied.m_dragImageRef.ptr == replacement && donor.m_dragImageRef.ptr == nullptr);
        Require(oldFlag.destroyed == 1);
        Require(replacementFlag.destroyed == 0);
        Destroy2(&occupied);
        Require(replacementFlag.destroyed == 0);
        Destroy2(&donor);
        cairo_surface_destroy(replacement);
        Require(replacementFlag.destroyed == 1);

        SurfaceFlag selfFlag;
        CairoSurface* self = TrackedSurface(selfFlag);
        cairo_surface_reference(self);
        DragImage selfTarget;
        Construct2(&selfTarget);
        selfTarget.m_dragImageRef.ptr = self;
        Require(&Assign(&selfTarget, &selfTarget) == &selfTarget);
        Require(selfTarget.m_dragImageRef.ptr == self);
        Require(selfFlag.destroyed == 0);
        Destroy2(&selfTarget);
        Require(selfFlag.destroyed == 0);
        cairo_surface_destroy(self);
        Require(selfFlag.destroyed == 1);
    }

    static bool HasFilledIndicatorData(const DragImage& image) {
        if (!image.m_indicatorData.engaged) return false;
        const TextIndicatorData& data = image.m_indicatorData.value;
        const auto& rects = data.textRectsInBoundingRectCoordinates;
        return rects.size == 2 && rects.buffer[0].x() == 13.0f && rects.buffer[0].y() == 14.0f && rects.buffer[1].width() == 19.0f
            && rects.buffer[1].height() == 20.0f && data.selectionRectInRootViewCoordinates.x() == 1.0f
            && data.textBoundingRectInRootViewCoordinates.width() == 7.0f
            && data.contentImageWithoutSelectionRectInRootViewCoordinates.height() == 12.0f && data.contentImageScaleFactor == 2.5f
            && data.estimatedBackgroundColor.m_colorAndFlags == TForm::Colors[0]
            && data.presentationTransition == TextIndicatorPresentationTransition::FadeIn && data.options.storage == 0x0007;
    }

    static void CopiesIndicatorData() {
        for (auto moveConstruct : {&Move1, &Move2}) {
            DragImage source;
            Construct2(&source);
            Engage(source);
            FillIndicatorData(source.m_indicatorData.value);
            DragImage target;
            Construct2(&target);
            moveConstruct(&target, &source);
            Require(!target.m_dragImageRef.ptr);
            Require(HasFilledIndicatorData(target) && HasFilledIndicatorData(source));
            const auto& copiedRects = target.m_indicatorData.value.textRectsInBoundingRectCoordinates;
            Require(copiedRects.buffer != source.m_indicatorData.value.textRectsInBoundingRectCoordinates.buffer && copiedRects.capacity == (TForm::CopiesCapacity ? 4 : 2));
            Destroy2(&source);
            Destroy2(&target);
        }

        DragImage from;
        DragImage onto;
        Construct2(&from);
        Construct2(&onto);
        Engage(from);
        FillIndicatorData(from.m_indicatorData.value);
        Engage(onto);
        auto& ontoRects = onto.m_indicatorData.value.textRectsInBoundingRectCoordinates;
        ontoRects.append(FloatRect{FloatPoint{1.0f, 1.0f}, FloatSize{1.0f, 1.0f}});
        const FloatRect* const ontoBuffer = ontoRects.buffer;
        Require(ontoRects.capacity == 4);
        Assign(&onto, &from);
        Require(HasFilledIndicatorData(onto) && HasFilledIndicatorData(from));
        Require(ontoRects.buffer == ontoBuffer && ontoRects.capacity == 4);
        auto& fromRects = from.m_indicatorData.value.textRectsInBoundingRectCoordinates;
        for (int i = 0; i < 3; ++i) fromRects.append(FloatRect{FloatPoint{2.0f, 2.0f}, FloatSize{2.0f, 2.0f}});
        Assign(&onto, &from);
        Require(ontoRects.size == 5 && ontoRects.capacity == 5 && ontoRects.buffer[4].width() == 2.0f);
        Destroy2(&from);
        Destroy2(&onto);

        DragImage resetTarget;
        DragImage resetSource;
        Construct2(&resetTarget);
        Construct2(&resetSource);
        Engage(resetTarget);
        FillIndicatorData(resetTarget.m_indicatorData.value);
        Assign(&resetTarget, &resetSource);
        Require(!resetTarget.m_indicatorData.engaged);
        Require(resetTarget.m_indicatorData.value.textRectsInBoundingRectCoordinates.buffer == nullptr);
        Require(!resetSource.m_indicatorData.engaged);
        Destroy2(&resetTarget);
        Destroy2(&resetSource);
    }

    static void CopiesVisiblePath() {
        SurfaceFlag flag;
        CairoContext* const context = TrackedContext(flag);
        DragImage source;
        Construct2(&source);
        FillPath(source, context, 3.0f);
        DragImage target;
        Construct2(&target);
        Move1(&target, &source);
        Require(HasPath(target, 3.0f) && HasPath(source, 3.0f));
        Require(target.m_visiblePath.value.context != context && source.m_visiblePath.value.context == context);
        Require(target.m_visiblePath.value.elements->begin() != source.m_visiblePath.value.elements->begin());
        Require(target.m_visiblePath.value.elements->Capacity() == (TForm::CopiesCapacity ? source.m_visiblePath.value.elements->Capacity() : 1));
        Destroy2(&source);
        Require(flag.destroyed == 1);
        Require(HasPath(target, 3.0f));
        Destroy2(&target);

        DragImage withoutContext;
        DragImage recipient;
        Construct2(&withoutContext);
        Construct2(&recipient);
        withoutContext.m_visiblePath.engaged = true;
        withoutContext.m_visiblePath.value.elements.emplace();
        Assign(&recipient, &withoutContext);
        Require(recipient.m_visiblePath.engaged && !recipient.m_visiblePath.value.context);
        Require(!recipient.m_visiblePath.value.elements);
        Assign(&recipient, &withoutContext);
        Require(recipient.m_visiblePath.value.elements && !recipient.m_visiblePath.value.elements->begin());
        Destroy2(&withoutContext);
        Destroy2(&recipient);
    }

    static void DestructsFullyPopulatedReproducibleState() {
        for (auto destruct : {&Destroy1, &Destroy2}) {
            SurfaceFlag flag;
            SurfaceFlag pathFlag;
            CairoSurface* surface = TrackedSurface(flag);
            DragImage image;
            Construct2(&image);
            image.m_dragImageRef.ptr = surface;
            Engage(image);
            FillIndicatorData(image.m_indicatorData.value);
            FillPath(image, TrackedContext(pathFlag), 1.0f);
            destruct(&image);
            Require(flag.destroyed == 1);
            Require(pathFlag.destroyed == 1);
            Require(!image.m_visiblePath.value.elements);
        }
        DragImage nullPath;
        Construct2(&nullPath);
        nullPath.m_visiblePath.engaged = true;
        Destroy1(&nullPath);
    }

    static void ReleasesImages() {
        for (auto destruct : {&Destroy1, &Destroy2}) {
            CountedImage highlight(1);
            CountedImage withoutSelection(1);
            CountedImage content(1);
            for (auto move : {&Move1, &Move2}) {
                DragImage source;
                DragImage target;
                Construct2(&source);
                Engage(source);
                FillIndicatorData(source.m_indicatorData.value);
                HoldImages(source.m_indicatorData.value, highlight, withoutSelection, content);
                move(&target, &source);
                Require(HoldsImages(source.m_indicatorData.value, highlight.Get(), withoutSelection.Get(), content.Get()));
                Require(HoldsImages(target.m_indicatorData.value, highlight.Get(), withoutSelection.Get(), content.Get()));
                Require(highlight.References() == 2 && withoutSelection.References() == 2 && content.References() == 2);
                destruct(&target);
                Require(highlight.References() == 1 && withoutSelection.References() == 1 && content.References() == 1);
                Require(HoldsImages(target.m_indicatorData.value, nullptr, nullptr, nullptr) && CountedImage::WereDestroyed({}));
                Assign(&source, &source);
                source.m_indicatorData.value.contentImageWithHighlight.ptr = nullptr;
                source.m_indicatorData.value.contentImageWithoutSelection.ptr = nullptr;
                source.m_indicatorData.value.contentImage.ptr = nullptr;
                destruct(&source);
            }
            DragImage last;
            Construct2(&last);
            Engage(last);
            HoldImages(last.m_indicatorData.value, highlight, withoutSelection, content);
            destruct(&last);
            Require(CountedImage::WereDestroyed({content.Get(), withoutSelection.Get(), highlight.Get()}));
        }
    }

    static void AssignsImages() {
        CountedImage old(1);
        CountedImage kept(5);
        CountedImage incoming(1);
        DragImage target;
        DragImage source;
        DragImage empty;
        for (DragImage* image : {&target, &source, &empty}) Construct2(image);
        Engage(target);
        Engage(source);
        HoldImages(target.m_indicatorData.value, old, kept, kept);
        source.m_indicatorData.value.contentImageWithoutSelection.ptr = incoming.Get();
        source.m_indicatorData.value.contentImage.ptr = kept.Get();
        Assign(&target, &source);
        Require(HoldsImages(target.m_indicatorData.value, nullptr, incoming.Get(), kept.Get()) && HoldsImages(source.m_indicatorData.value, nullptr, incoming.Get(), kept.Get()));
        Require(incoming.References() == 2 && kept.References() == 4);
        Require(CountedImage::WereDestroyed({old.Get()}));
        Assign(&source, &empty);
        Require(!source.m_indicatorData.engaged && incoming.References() == 1 && kept.References() == 3);
        Assign(&source, &target);
        Require(HoldsImages(source.m_indicatorData.value, nullptr, incoming.Get(), kept.Get()) && incoming.References() == 2 && kept.References() == 4);
        for (DragImage* image : {&target, &source, &empty}) Destroy2(image);
        Require(kept.References() == 2 && CountedImage::WereDestroyed({incoming.Get()}));
    }

    static void RefusesUnreachableImages() {
        GuestPages pages;
        GuestPages readOnly;
        readOnly.MakeReadOnly();
        Image withoutTable{nullptr, 1};
        alignas(Image) unsigned char misaligned[2 * sizeof(Image)]{};
        CountedImage valid(2);
        std::memcpy(misaligned + 4, static_cast<const void*>(valid.Get()), sizeof(Image));
        SurfaceFlag flag;
        CairoSurface* const surface = TrackedSurface(flag);
        for (void* const address : {reinterpret_cast<void*>(8), static_cast<void*>(misaligned + 4), static_cast<void*>(pages.LastBytes(8)), static_cast<void*>(readOnly.LastBytes(16)), static_cast<void*>(&withoutTable)}) {
            auto* const broken = static_cast<Image*>(address);
            for (auto member : {&TextIndicatorData::contentImageWithHighlight, &TextIndicatorData::contentImageWithoutSelection, &TextIndicatorData::contentImage}) {
                DragImage image;
                DragImage other;
                Construct2(&image);
                Construct2(&other);
                image.m_dragImageRef.ptr = surface;
                Engage(image);
                HoldImages(image.m_indicatorData.value, valid, valid, valid);
                (image.m_indicatorData.value.*member).ptr = broken;
                for (auto destruct : {&Destroy1, &Destroy2}) Require(ThrowsNotImplemented([&] { destruct(&image); }));
                Require(ThrowsNotImplemented([&] { Assign(&image, &other); }) && ThrowsNotImplemented([&] { Assign(&other, &image); }));
                for (auto move : {&Move1, &Move2}) Require(IsGuestFault([&] { move(&other, &image); }));
                Require(image.m_dragImageRef.ptr == surface && image.m_indicatorData.engaged && (image.m_indicatorData.value.*member).ptr == broken);
                Require(!other.m_dragImageRef.ptr && !other.m_indicatorData.engaged && valid.References() == 2 && flag.destroyed == 0);
            }
        }
        cairo_surface_destroy(surface);
        Require(flag.destroyed == 1 && CountedImage::WereDestroyed({}));
    }

    static void MoveConstructSharesColor() {
        StoredColor components{1, {0.25f, 0.5f, 0.75f, 1.0f}, 0};
        const std::uint64_t color = TForm::OutOfLine | reinterpret_cast<std::uintptr_t>(&components);
        for (auto moveConstruct : {&Move1, &Move2}) {
            DragImage source;
            DragImage target;
            Construct2(&source);
            Engage(source);
            source.m_indicatorData.value.estimatedBackgroundColor.m_colorAndFlags = color;
            const std::uint32_t before = components.refCount;
            moveConstruct(&target, &source);
            Require(components.refCount == before + 1);
            for (DragImage* image : {&target, &source}) {
                Require(image->m_indicatorData.engaged && image->m_indicatorData.value.estimatedBackgroundColor.m_colorAndFlags == color);
                image->m_indicatorData.value.estimatedBackgroundColor.m_colorAndFlags = TForm::InvalidColor;
                Destroy2(image);
            }
        }
    }

    static void MoveAssignReplacesVisiblePath() {
        SurfaceFlag targetFlag;
        SurfaceFlag sourceFlag;
        CairoContext* const targetContext = TrackedContext(targetFlag);
        DragImage target;
        DragImage source;
        Construct2(&target);
        Construct2(&source);
        FillPath(target, targetContext, 5.0f);
        cairo_line_to(targetContext, 6.0, 6.0);
        FillPath(source, TrackedContext(sourceFlag), 7.0f);
        Require(&Assign(&target, &source) == &target);
        Require(target.m_visiblePath.value.context == targetContext);
        Require(HasPath(target, 7.0f) && HasPath(source, 7.0f));
        double left = 0, top = 0, right = 0, bottom = 0;
        cairo_path_extents(targetContext, &left, &top, &right, &bottom);
        Require(right - left == 0 && bottom - top == 0);

        source.m_visiblePath.value.elements.reset();
        Assign(&target, &source);
        Require(HasContextPoint(target.m_visiblePath.value, 7.0) && !target.m_visiblePath.value.elements);

        DragImage withoutContext;
        Construct2(&withoutContext);
        withoutContext.m_visiblePath.engaged = true;
        Assign(&target, &withoutContext);
        Require(targetFlag.destroyed == 1);
        Require(target.m_visiblePath.engaged && !target.m_visiblePath.value.context && target.m_visiblePath.value.elements);

        Assign(&target, &source);
        Require(HasContextPoint(target.m_visiblePath.value, 7.0));
        DragImage empty;
        Construct2(&empty);
        Assign(&target, &empty);
        Require(!target.m_visiblePath.engaged && !empty.m_visiblePath.engaged && sourceFlag.destroyed == 0);
        for (DragImage* image : {&target, &source, &withoutContext, &empty}) Destroy2(image);
        Require(sourceFlag.destroyed == 1);
    }

    static void SelfMoveAssignKeepsPopulatedState() {
        SurfaceFlag flag;
        SurfaceFlag pathFlag;
        CairoSurface* surface = TrackedSurface(flag);
        CairoContext* const context = TrackedContext(pathFlag);
        DragImage image;
        Construct2(&image);
        image.m_dragImageRef.ptr = surface;
        Engage(image);
        FillIndicatorData(image.m_indicatorData.value);
        const FloatRect* buffer = image.m_indicatorData.value.textRectsInBoundingRectCoordinates.buffer;
        FillPath(image, context, 7.0f);
        Require(&Assign(&image, &image) == &image);
        Require(image.m_dragImageRef.ptr == surface);
        Require(image.m_indicatorData.engaged);
        Require(image.m_indicatorData.value.textRectsInBoundingRectCoordinates.buffer == buffer);
        Require(image.m_indicatorData.value.textRectsInBoundingRectCoordinates.size == 2);
        Require(image.m_visiblePath.engaged && image.m_visiblePath.value.context == context);
        Require(HasElement(image.m_visiblePath.value, 7.0f));
        Destroy2(&image);
        Require(flag.destroyed == 1);
        Require(pathFlag.destroyed == 1);
    }

    static void MoveAssignThrowsAtomically() {
        SurfaceFlag flag;
        CairoSurface* surface = TrackedSurface(flag);
        DragImage target;
        DragImage source;
        Construct2(&target);
        Construct2(&source);
        target.m_dragImageRef.ptr = surface;
        Engage(target);
        FillIndicatorData(target.m_indicatorData.value);
        target.m_indicatorData.value.contentImage.ptr = reinterpret_cast<Image*>(1);
        const FloatRect* bufferBefore = target.m_indicatorData.value.textRectsInBoundingRectCoordinates.buffer;
        Require(ThrowsNotImplemented([&] { Assign(&target, &source); }));
        Require(flag.destroyed == 0);
        Require(target.m_dragImageRef.ptr == surface);
        Require(target.m_indicatorData.engaged);
        Require(target.m_indicatorData.value.textRectsInBoundingRectCoordinates.buffer == bufferBefore);
        Require(target.m_indicatorData.value.contentImage.ptr == reinterpret_cast<Image*>(1));
        _ZN3WTF8fastFreeEPv(target.m_indicatorData.value.textRectsInBoundingRectCoordinates.buffer);
        target.m_indicatorData.value.textRectsInBoundingRectCoordinates.buffer = nullptr;
        target.m_indicatorData.engaged = false;
        Destroy2(&target);
        Destroy2(&source);
        Require(flag.destroyed == 1);
    }

    static void CopiesEstimatedBackgroundColor() {
        DragImage target;
        DragImage source;
        Construct2(&target);
        Construct2(&source);
        Engage(target);
        target.m_indicatorData.value.estimatedBackgroundColor.m_colorAndFlags = TForm::Colors[0];
        Engage(source);
        source.m_indicatorData.value.estimatedBackgroundColor.m_colorAndFlags = TForm::Colors[1];
        Assign(&target, &source);
        Require(target.m_indicatorData.value.estimatedBackgroundColor.m_colorAndFlags == TForm::Colors[1]);
        Require(source.m_indicatorData.value.estimatedBackgroundColor.m_colorAndFlags == TForm::Colors[1]);
        Destroy2(&target);
        Destroy2(&source);
    }

    static void HoldColor(DragImage& image, const StoredColor* components) {
        image.m_indicatorData.engaged = true;
        image.m_indicatorData.value.estimatedBackgroundColor.m_colorAndFlags = TForm::OutOfLine | reinterpret_cast<std::uintptr_t>(components);
    }

    static bool HoldsColor(const DragImage& image, const StoredColor* components) {
        return image.m_indicatorData.engaged && image.m_indicatorData.value.estimatedBackgroundColor.m_colorAndFlags == (TForm::OutOfLine | reinterpret_cast<std::uintptr_t>(components));
    }

    static void ReleasesOutOfLineColor() {
        auto* const held = NewComponents(4, 0.125f);
        for (auto destruct : {&Destroy1, &Destroy2}) {
            DragImage image;
            Construct2(&image);
            HoldColor(image, held);
            destruct(&image);
        }
        Require(held->refCount == 2);

        DragImage target;
        DragImage source;
        DragImage empty;
        for (DragImage* image : {&target, &source, &empty}) Construct2(image);
        auto* const copied = NewComponents(2, 0.25f);
        auto* const equal = NewComponents(1, 0.25f);
        HoldColor(target, held);
        HoldColor(source, copied);
        Assign(&target, &source);
        Require(HoldsColor(target, copied) && HoldsColor(source, copied) && held->refCount == 1 && copied->refCount == 3);
        HoldColor(source, equal);
        Assign(&target, &source);
        Require(HoldsColor(target, copied) && HoldsColor(source, equal) && copied->refCount == 3 && equal->refCount == 1);
        Assign(&target, &empty);
        Require(!target.m_indicatorData.engaged && copied->refCount == 2);
        HoldColor(source, copied);
        Assign(&target, &source);
        Require(HoldsColor(target, copied) && HoldsColor(source, copied) && copied->refCount == 3);
        for (DragImage* image : {&target, &source, &empty}) Destroy2(image);
        Require(copied->refCount == 1);
        for (auto* components : {held, copied, equal}) _ZN3WTF8fastFreeEPv(components);
    }

    static void UnreadableColorsChangeNothing() {
        SurfaceFlag targetFlag;
        SurfaceFlag sourceFlag;
        const auto* const unreadable = reinterpret_cast<const StoredColor*>(8);
        auto* const held = NewComponents(2, 0.125f);
        DragImage target;
        DragImage source;
        for (DragImage* image : {&target, &source}) Construct2(image);
        CairoSurface* const targetSurface = target.m_dragImageRef.ptr = TrackedSurface(targetFlag);
        CairoSurface* const sourceSurface = source.m_dragImageRef.ptr = TrackedSurface(sourceFlag);
        const auto isUnchanged = [&](const StoredColor* targetColor, const StoredColor* sourceColor) {
            return target.m_dragImageRef.ptr == targetSurface && source.m_dragImageRef.ptr == sourceSurface && targetFlag.destroyed == 0 && sourceFlag.destroyed == 0
                && HoldsColor(target, targetColor) && HoldsColor(source, sourceColor) && held->refCount == 2;
        };
        HoldColor(target, held);
        HoldColor(source, unreadable);
        Require(ThrowsNotImplemented([&] { Assign(&target, &source); }));
        Require(isUnchanged(held, unreadable));
        for (auto moveConstruct : {&Move1, &Move2}) {
            alignas(DragImage) unsigned char storage[sizeof(DragImage)];
            ConstructDefaultStorage(storage);
            Require(IsGuestFault([&] { moveConstruct(reinterpret_cast<DragImage*>(storage), &source); }));
            Require(isUnchanged(held, unreadable) && storage[0] == 0xAB && storage[sizeof(DragImage) - 1] == 0xAB);
        }
        HoldColor(target, unreadable);
        HoldColor(source, held);
        Require(ThrowsNotImplemented([&] { Assign(&target, &source); }));
        for (auto destruct : {&Destroy1, &Destroy2}) Require(ThrowsNotImplemented([&] { destruct(&target); }));
        Require(isUnchanged(unreadable, held));
        HoldColor(target, held);
        for (DragImage* image : {&target, &source}) Destroy2(image);
        Require(targetFlag.destroyed == 1 && sourceFlag.destroyed == 1);
    }

    static void LeavesTheMemoryBehindTheObject() {
        alignas(8) unsigned char storage[2][sizeof(Object)];
        std::memset(storage, 0xAB, sizeof(storage));
        auto* const target = reinterpret_cast<DragImage*>(storage[0]);
        auto* const source = reinterpret_cast<DragImage*>(storage[1]);
        SurfaceFlag flag;
        Construct1(source);
        Engage(*source);
        FillIndicatorData(source->m_indicatorData.value);
        FillPath(*source, TrackedContext(flag), 9.0f);
        Move1(target, source);
        Assign(target, source);
        Assign(source, target);
        Require(HasFilledIndicatorData(*target) && HasFilledIndicatorData(*source) && HasPath(*target, 9.0f) && HasPath(*source, 9.0f));
        for (auto* image : {target, source}) Destroy1(image);
        Require(flag.destroyed == 1);
        for (const auto& bytes : storage) Require(std::all_of(bytes + sizeof(DragImage), bytes + sizeof(Object), [](unsigned char byte) { return byte == 0xAB; }));
    }

    static void TestAll(std::uint32_t version) {
        ProgramSdkVersion::Set(version);
        LeavesTheMemoryBehindTheObject();
        DefaultConstructsEmpty();
        MovesEmptyState();
        MovesSurfaceBetweenImages();
        CopiesIndicatorData();
        CopiesEstimatedBackgroundColor();
        ReleasesOutOfLineColor();
        CopiesVisiblePath();
        DestructsFullyPopulatedReproducibleState();
        ReleasesImages();
        AssignsImages();
        RefusesUnreachableImages();
        MoveConstructSharesColor();
        MoveAssignReplacesVisiblePath();
        SelfMoveAssignKeepsPopulatedState();
        MoveAssignThrowsAtomically();
        UnreadableColorsChangeNothing();
    }
};

static void StopsBelow3() {
    ProgramSdkVersion::Set(0x02FFFFFF);
    alignas(8) unsigned char storage[2][sizeof(Object)];
    std::memset(storage, 0xAB, sizeof(storage));
    auto* const image = reinterpret_cast<Object*>(storage[0]);
    auto* const other = reinterpret_cast<Object*>(storage[1]);
    for (auto construct : {&_ZN7WebCore9DragImageC1Ev, &_ZN7WebCore9DragImageC2Ev}) Require(ThrowsNotImplemented([&] { construct(image); }));
    for (auto move : {&_ZN7WebCore9DragImageC1EOS0_, &_ZN7WebCore9DragImageC2EOS0_}) Require(ThrowsNotImplemented([&] { move(image, other); }));
    for (auto destruct : {&_ZN7WebCore9DragImageD1Ev, &_ZN7WebCore9DragImageD2Ev}) Require(ThrowsNotImplemented([&] { destruct(image); }));
    Require(ThrowsNotImplemented([&] { _ZN7WebCore9DragImageaSEOS0_(image, other); }));
    for (const auto& bytes : storage) Require(std::all_of(std::begin(bytes), std::end(bytes), [](unsigned char byte) { return byte == 0xAB; }));
}

template<typename TImage>
static void RefusesUnreachableObjects(std::uint32_t version) {
    ProgramSdkVersion::Set(version);
    alignas(8) unsigned char storage[sizeof(TImage)];
    auto* const image = reinterpret_cast<Object*>(storage);
    CutGuest<TImage> cut;
    auto* const cutImage = reinterpret_cast<Object*>(cut.Get());
    for (const auto function : {&_ZN7WebCore9DragImageC1Ev, &_ZN7WebCore9DragImageC2Ev, &_ZN7WebCore9DragImageD1Ev, &_ZN7WebCore9DragImageD2Ev}) Require(RefusesGuest([&] { function(cutImage); }));
    _ZN7WebCore9DragImageC1Ev(image);
    for (const auto move : {&_ZN7WebCore9DragImageC1EOS0_, &_ZN7WebCore9DragImageC2EOS0_}) Require(RefusesGuest([&] { move(cutImage, image); }) && RefusesGuest([&] { move(image, cutImage); }));
    Require(RefusesGuest([&] { _ZN7WebCore9DragImageaSEOS0_(cutImage, image); }) && RefusesGuest([&] { _ZN7WebCore9DragImageaSEOS0_(image, cutImage); }));
    Require(cut.IsUntouched());
    _ZN7WebCore9DragImageD1Ev(image);
}

int main() {
    StopsBelow3();
    for (const std::uint32_t version : {0x03000000u, 0x05FFFFFFu}) Tests<Form610>::TestAll(version);
    for (const std::uint32_t version : {0x06000000u, 0x08FFFFFFu}) Tests<Form613>::TestAll(version);
    RefusesUnreachableObjects<Form610::DragImage>(0x05000000);
    RefusesUnreachableObjects<Form613::DragImage>(0x08000000);
    RefusesUnreachableObjects<Object>(0x09000000);
    std::puts("DragImage before 9.00 passed");
    return 0;
}
