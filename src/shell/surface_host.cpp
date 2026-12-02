/// @file surface_host.cpp
/// @brief Per-surface element tree and rendering host implementation.

#include "enki/shell/surface_host.hpp"
#include "../rendering/nisaba_interop.hpp"

#include <nisaba/gpu/gpu_canvas.hpp>
#include <nisaba/gpu/gpu_device.hpp>
#include <nisaba/gpu/gpu_surface.hpp>


#if defined(__ANDROID__)
#include <GLES3/gl3.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <GL/gl.h>
#else
#include <GL/gl.h>
#endif

#ifndef GL_FRAMEBUFFER_BINDING
#define GL_FRAMEBUFFER_BINDING 0x8CA6
#endif

#include <iostream>
#include <algorithm>

namespace enki {

// Forward declaration of internal canvas wrapper factory
std::unique_ptr<Canvas> createCanvasWrapper(void* sk_canvas);

SurfaceHost::SurfaceHost(std::unique_ptr<Window> window, WidgetPtr root_widget)
    : window_(std::move(window)), root_widget_(std::move(root_widget)) {
    if (window_) {
        window_->onClose().connect([this] { on_close_.emit(); });
    }
    initTree(root_widget_);
}

SurfaceHost::SurfaceHost(std::unique_ptr<LayerSurface> layer_surface, WidgetPtr root_widget)
    : layer_surface_(std::move(layer_surface)), root_widget_(std::move(root_widget)) {
    if (layer_surface_) {
        layer_surface_->onClose().connect([this] { on_close_.emit(); });
    }
    initTree(root_widget_);
}

SurfaceHost::~SurfaceHost() {
    on_close_.disconnectAll();
    if (window_) {
        window_->onClose().disconnectAll();
    }
    if (layer_surface_) {
        layer_surface_->onClose().disconnectAll();
    }
    if (root_element_) {
        root_element_->unmount();
    }
    if (window_) {
        window_->makeCurrent();
    }
    cached_surface_.reset();
    root_element_.reset();
    build_owner_.reset();
}

SurfaceHost::SurfaceHost(SurfaceHost&&) noexcept = default;
SurfaceHost& SurfaceHost::operator=(SurfaceHost&&) noexcept = default;

void SurfaceHost::initTree(WidgetPtr root) {
    if (!root) return;
    build_owner_ = std::make_unique<BuildOwner>();
    root_element_ = root->createElement();
    if (root_element_) {
        root_element_->setOwner(build_owner_.get());
        root_element_->mount(nullptr, 0);
        build_owner_->buildScope(root_element_.get());
    }
}

void SurfaceHost::setRootWidget(WidgetPtr root) {
    root_widget_ = std::move(root);
    if (!root_element_) {
        initTree(root_widget_);
    } else if (root_widget_) {
        root_element_->update(root_widget_);
    }
}

void SurfaceHost::rebuild() {
    if (build_owner_ && root_element_) {
        build_owner_->buildScope(root_element_.get());
    }
}

void SurfaceHost::layout() {
    if (!root_element_) return;
    RenderObject* ro = root_element_->findRenderObject();
    if (!ro) return;

    Size sz = getSize();
    if (sz.width <= 0 || sz.height <= 0) return;

    if (ro->needsLayout()) {
        ro->layout(sz.width, sz.height);
    }
}

void SurfaceHost::makeCurrent() {
    if (window_) {
        window_->makeCurrent();
    } else if (layer_surface_) {
        layer_surface_->makeCurrent();
    }
}

void SurfaceHost::recreateGpuSurface(const std::shared_ptr<nisaba::gpu::GpuDevice>& gpu_dev, int w, int h) {
    if (w <= 0 || h <= 0 || !gpu_dev) return;

    makeCurrent();

    GLint fbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fbo);

    cached_surface_ = nisaba::gpu::GpuSurface::from_screen(
        gpu_dev,
        static_cast<uint32_t>(w),
        static_cast<uint32_t>(h),
        static_cast<uint32_t>(fbo)
    );
    cached_gpu_canvas_ = cached_surface_
        ? std::make_unique<nisaba::gpu::GpuCanvas>(cached_surface_)
        : nullptr;

    cached_w_ = w;
    cached_h_ = h;
}

void SurfaceHost::paint(const std::shared_ptr<nisaba::gpu::GpuDevice>& gpu_dev, Color clear_color) {
    if (!root_element_ || !gpu_dev) return;
    RenderObject* ro = root_element_->findRenderObject();
    if (!ro) return;

    Size sz = getSize();
    int w = static_cast<int>(sz.width);
    int h = static_cast<int>(sz.height);
    if (w <= 0 || h <= 0) return;

    makeCurrent();

    if (!cached_surface_ || !cached_gpu_canvas_) {
        recreateGpuSurface(gpu_dev, w, h);
    } else if (cached_w_ != w || cached_h_ != h) {
        if (!cached_gpu_canvas_->resize(static_cast<uint32_t>(w), static_cast<uint32_t>(h))) {
            recreateGpuSurface(gpu_dev, w, h);
        } else {
            cached_w_ = w;
            cached_h_ = h;
        }
    }

    if (!cached_surface_ || !cached_gpu_canvas_) return;

    cached_gpu_canvas_->reset_state();
    cached_gpu_canvas_->clear(detail::toNisabaColor(clear_color));

    auto canvas = createCanvasWrapper(static_cast<nisaba::ICanvas*>(cached_gpu_canvas_.get()));
    PaintContext pctx{*canvas, Point{0.0f, 0.0f}, Rect{0.0f, 0.0f, sz.width, sz.height}, 1.0f};
    ro->paint(pctx);

    cached_gpu_canvas_->flush();
}

void SurfaceHost::swapBuffers() {
    if (window_) {
        window_->swapBuffers();
    } else if (layer_surface_) {
        layer_surface_->swapBuffers();
    }
}

bool SurfaceHost::needsRedraw() const {
    if (!build_owner_ || !root_element_) return false;
    RenderObject* ro = root_element_->findRenderObject();
    return build_owner_->hasDirtyElements() || (ro && ro->needsLayout());
}

void* SurfaceHost::getNativeHandle() const {
    if (window_) return window_->getNativeHandle();
    if (layer_surface_) return layer_surface_->getNativeHandle();
    return nullptr;
}

Size SurfaceHost::getSize() const {
    if (window_) return window_->getSize();
    if (layer_surface_) return layer_surface_->getSize();
    return {0.0f, 0.0f};
}

float SurfaceHost::getDpiScale() const {
    if (window_) return window_->getDpiScale();
    if (layer_surface_) return layer_surface_->getDpiScale();
    return 1.0f;
}

// ── Pointer Event Dispatching ────────────────────────────────────

void SurfaceHost::handlePointerDown(float x, float y, MouseButton btn) {
    if (!root_element_) return;
    RenderObject* ro = root_element_->findRenderObject();
    if (!ro) return;

    is_pointer_down_ = true;
    active_button_   = btn;
    last_pointer_x_  = x;
    last_pointer_y_  = y;
    active_pointer_targets_.clear();

    HitTestResult result;
    ro->hitTest(result, {x, y});

    for (const auto& entry : result.path()) {
        if (entry.target && RenderObject::isAlive(entry.target)) {
            active_pointer_targets_.push_back(entry.target);
            PointerEvent ev{
                .type          = PointerEvent::Down,
                .position      = {x, y},
                .localPosition = entry.localPosition,
                .button        = btn
            };
            entry.target->handlePointerDown(ev);
        }
    }
}

void SurfaceHost::handlePointerUp(float x, float y, MouseButton btn) {
    is_pointer_down_ = false;
    last_pointer_x_  = x;
    last_pointer_y_  = y;

    if (!active_pointer_targets_.empty()) {
        for (RenderObject* ro : active_pointer_targets_) {
            if (RenderObject::isAlive(ro)) {
                Rect bounds = ro->globalBounds();
                Point localPos = {x - bounds.x, y - bounds.y};
                PointerEvent ev{
                    .type          = PointerEvent::Up,
                    .position      = {x, y},
                    .localPosition = localPos,
                    .button        = btn
                };
                ro->handlePointerUp(ev);
            }
        }
        active_pointer_targets_.clear();
    } else {
        if (!root_element_) return;
        RenderObject* ro = root_element_->findRenderObject();
        if (!ro) return;

        HitTestResult result;
        ro->hitTest(result, {x, y});

        for (const auto& entry : result.path()) {
            if (entry.target && RenderObject::isAlive(entry.target)) {
                PointerEvent ev{
                    .type          = PointerEvent::Up,
                    .position      = {x, y},
                    .localPosition = entry.localPosition,
                    .button        = btn
                };
                entry.target->handlePointerUp(ev);
            }
        }
    }
}

void SurfaceHost::handlePointerMove(float x, float y) {
    last_pointer_x_ = x;
    last_pointer_y_ = y;

    if (!root_element_) return;
    RenderObject* ro = root_element_->findRenderObject();
    if (!ro) return;

    if (is_pointer_down_) {
        for (RenderObject* target : active_pointer_targets_) {
            if (RenderObject::isAlive(target)) {
                Rect bounds = target->globalBounds();
                Point localPos = {x - bounds.x, y - bounds.y};
                PointerEvent ev{
                    .type          = PointerEvent::Move,
                    .position      = {x, y},
                    .localPosition = localPos,
                    .button        = active_button_
                };
                target->handlePointerMove(ev);
            }
        }
    }

    HitTestResult result;
    ro->hitTest(result, {x, y});

    std::unordered_set<RenderObject*> current_hovered;

    for (const auto& entry : result.path()) {
        if (entry.target && RenderObject::isAlive(entry.target)) {
            current_hovered.insert(entry.target);

            if (!is_pointer_down_) {
                PointerEvent ev{
                    .type          = PointerEvent::Move,
                    .position      = {x, y},
                    .localPosition = entry.localPosition,
                    .button        = MouseButton::None
                };
                entry.target->handlePointerMove(ev);
            }
        }
    }

    // Exited targets
    for (RenderObject* target : hovered_targets_) {
        if (RenderObject::isAlive(target) && current_hovered.find(target) == current_hovered.end()) {
            target->handlePointerExit({});
        }
    }

    // Entered targets
    for (RenderObject* target : current_hovered) {
        if (RenderObject::isAlive(target) && hovered_targets_.find(target) == hovered_targets_.end()) {
            target->handlePointerEnter({});
        }
    }

    hovered_targets_ = std::move(current_hovered);
}

void SurfaceHost::handleScroll(float dx, float dy) {
    if (!root_element_) return;
    RenderObject* ro = root_element_->findRenderObject();
    if (!ro) return;

    HitTestResult result;
    ro->hitTest(result, {last_pointer_x_, last_pointer_y_});

    for (const auto& entry : result.path()) {
        if (entry.target && RenderObject::isAlive(entry.target) && entry.target->handlesScroll()) {
            entry.target->handlePointerScroll(dx, dy);
            break;
        }
    }
}

} // namespace enki
