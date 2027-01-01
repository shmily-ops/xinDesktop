// Drawing, paging, drag and search methods split out of launchpad_window.cpp.
#include "platform/windows/dock/launchpad_window_impl.h"

namespace lume::platform::windows {

void LaunchpadWindow::Impl::DrawHeaderControl(WidgetRect bounds, bool hot, float alpha) {
        const float radius = bounds.height * .5f;
        canvas->Rounded(bounds, radius, 0xffffff, (hot ? .17f : .095f) * alpha);
        canvas->OutlineRounded(bounds, radius, 0x0a111c, .85f, .28f * alpha);
        bounds.x += .8f; bounds.y += .8f; bounds.width -= 1.6f; bounds.height -= 1.6f;
        canvas->OutlineRounded(bounds, radius - .8f, 0xffffff, .7f, .20f * alpha);
    }

void LaunchpadWindow::Impl::DrawContent() {
        const float s = CollectionScale(), alpha = CollectionAlpha();
        const auto R = [this](const WidgetRect& r) { return MapCollectionRect(r); };
        const auto layout = PresentedLayout();
        if(acrylic && !CoversScreen()){
            const POINT origin{final.left,final.top};
            PaintAcrylic(*canvas,window,glass_scope::Dock,{0,0,width,height},Radius(),&origin);
        }
        if (CoversScreen()) {
            const auto& backdropBounds = zoom.active ? zoom.screenLayout.panel : layout.panel;
            const float mix = zoom.active ? zoom.value : 1.f;
            if (reducedMotion && material.State() == WidgetMaterialState::TransparentFallback)
                canvas->Rounded(backdropBounds, 0, 0x151b24, .91f * mix);
            else if ((slidingPage || collectionView) && BackdropShade() > 0)
                canvas->Rounded(backdropBounds, 0, 0, BackdropShade() / 255.f);
            canvas->Rounded(backdropBounds, 0, 0, 1.f / 255);
            if (zoom.active && !transparent)
                canvas->Rounded(zoom.panelLayout.panel, CornerRadius, 0x12202d, .42f * (1 - mix) * (1 - mix));
        } else if (tintAlpha > 0 && !transparent && !acrylic) {
            canvas->Rounded(layout.panel, CornerRadius, 0x12202d, .42f * tintAlpha);
        }
        if (collectionView && !compact) {
            if (collectionSharp) canvas->ImageFrame(collectionSharp, {0, 0, width, height}, 1 - alpha);
            if (collectionBackground) canvas->ImageFrame(collectionBackground, {0, 0, width, height}, alpha);
            else canvas->Rounded({0, 0, width, height}, Radius(), 0x07111f, .72f);
            canvas->Rounded({0, 0, width, height}, Radius(), 0x000000, .34f * alpha);
        }
        if (!CoversScreen()) canvas->Rounded({0, 0, width * s, height * s}, Radius() * s, 0xffffff, 1.f / 255);
        const auto field = R(layout.search);
        if (collectionView) {
            const auto back = R(layout.back);
            const float cx = back.x + back.width / 2, cy = back.y + back.height / 2;
            if (!compact) {
                if (hoverKind == HitKind::Back) canvas->Rounded(back, back.width / 2, 0xffffff, .10f);
                canvas->Line(cx + 5 * s, cy - 8 * s, cx - 3 * s, cy, 0xffffff, .9f, 1.8f * s);
                canvas->Line(cx - 3 * s, cy, cx + 5 * s, cy + 8 * s, 0xffffff, .9f, 1.8f * s);
            }
            const auto title = R(TitleField());
            if (!(renaming && !renameTile))
                canvas->Text(collectionTitle, {title.x + 4 * s, title.y, title.width - 8 * s, title.height}, 17 * s,
                             0xffffff, .95f * alpha, false, WidgetTextAlign::Center);
        }
        if (!collectionView || !compact) {
            canvas->ControlBackground(field, field.height / 2, searchShown && GetFocus() == search, alpha);
            const float gx = field.x + 22 * s, gy = field.y + field.height / 2 - 1 * s;
            canvas->AnnularSector(gx, gy, 5.2f * s, 6.6f * s, 0, 360, 0xffffff, .8f * alpha);
            canvas->Line(gx + 4.6f * s, gy + 4.6f * s, gx + 8.6f * s, gy + 8.6f * s, 0xffffff, .8f * alpha, 1.5f * s);
            if (!collectionView) {
                const auto add = R(layout.add);
                const float cx = add.x + add.width / 2, cy = add.y + add.height / 2, arm = 7.5f * s;
                canvas->ControlBackground(add, add.width / 2, hoverKind == HitKind::Add, alpha);
                canvas->Line(cx - arm, cy, cx + arm, cy, 0xffffff, .92f, 1.7f * s);
                canvas->Line(cx, cy - arm, cx, cy + arm, 0xffffff, .92f, 1.7f * s);
                if (!compact && MaximizeAvailable) {
                    // Maximize / restore: two diagonal arrows pointing out of
                    // (or back into) the centre.
                    const auto m = R(layout.maximize);
                    const float mx = m.x + m.width / 2, my = m.y + m.height / 2;
                    DrawHeaderControl(m, hoverKind == HitKind::Maximize, alpha);
                    const float inner = 1.6f * s, outer = 6.6f * s, head = 3.8f * s, stroke = 1.5f * s;
                    for (const float d : {1.f, -1.f}) {
                        // d = 1: towards the top right; d = -1: towards the bottom left.
                        const float ax = mx + d * inner, ay = my - d * inner, bx = mx + d * outer, by = my - d * outer;
                        canvas->Line(ax, ay, bx, by, 0xffffff, .92f, stroke);
                        // The arrowhead sits at the outer end to maximize, the inner end to restore.
                        const float tx = maximized ? ax : bx, ty = maximized ? ay : by;
                        const float back = maximized ? d : -d;
                        canvas->Line(tx, ty, tx + back * head, ty, 0xffffff, .92f, stroke);
                        canvas->Line(tx, ty, tx, ty - back * head, 0xffffff, .92f, stroke);
                    }
                }
            }
            if (!searchShown || SearchInPanel() || (renaming && renameTile)) {
                // Where PositionSearch puts the EDIT, so its raster lands 1:1.
                const WidgetRect text = compact ? WidgetRect{field.x, field.y + 2 * s, field.width, field.height - 4 * s}
                                                : SearchTextArea(field, s);
                if (searchFrame && typed.empty() && !renaming) canvas->ImageFrame(searchFrame, text, alpha);
                else if (renaming && !query.empty()) canvas->Text(OrganizerWide(query), text, 14 * s, 0xffffff, .95f);
                else if (!typed.empty()) canvas->Text(typed, text, 14 * s, 0xffffff, .95f);
                else canvas->Text(SearchPlaceholder(), text, 14 * s, 0xffffff, .74f * alpha);
            }
        }
        // Items; the dragged one floats above the rest.
        const auto items = CurrentPage();
        if (items.empty())
            canvas->Text(!query.empty() ? dock_ui::Text(L"没有找到匹配的项目", L"找不到相符的項目", L"No matching items") : collectionView ? dock_ui::Text(L"这个收纳还是空的", L"這個收納還是空的", L"This collection is empty") : dock_ui::Text(L"桌面上没有项目", L"桌面上沒有項目", L"No desktop items"),
                         R(layout.grid), 15 * s, 0xffffff, .6f, false, WidgetTextAlign::Center);
        int floating = -1;
        if (zoom.active) DrawZoomGrid();
        else if (slidingPage) DrawPageSlide(layout);
        else for (std::size_t i = 0; i < items.size(); ++i) {
            if (IsDragged(items[i])) { floating = static_cast<int>(i); continue; }
            DrawItem(items[i], i, layout, s, false);
        }
        // Pager.
        const int pages = Pages();
        if (pages > 1 && layout.dots) {
            const int first = std::clamp(page - 4, 0, std::max(0, pages - 9));
            for (int i = first; i < first + std::min(9, pages); ++i) {
                const auto dot = R(PagerDot(layout, page, pages, i));
                const bool active = i == page;
                const bool hovered = hoverKind == HitKind::Page && hover == i;
                const bool more = (i == first && first > 0) || (i == first + 8 && i + 1 < pages);
                const float diameter = (active ? 7.f : more ? 4.f : 6.f) * s;
                canvas->Ellipse({dot.x + (dot.width - diameter) / 2, dot.y + (dot.height - diameter) / 2,
                                 diameter, diameter}, 0xffffff, alpha * (active ? .98f : hovered ? .72f : .34f));
            }
        } else if (pages > 1) {
            const auto chevron = [&](WidgetRect r, bool left, float alpha) {
                r = R(r);
                const float x = r.x + r.width / 2, y = r.y + r.height / 2, d = (left ? 4.f : -4.f) * s;
                canvas->Line(x + d, y - 7 * s, x - d, y, 0xffffff, alpha, 1.6f * s);
                canvas->Line(x - d, y, x + d, y + 7 * s, 0xffffff, alpha, 1.6f * s);
            };
            chevron(layout.previous, true, page > 0 ? (hoverKind == HitKind::Previous ? 1.f : .7f) : .2f);
            chevron(layout.next, false, page + 1 < pages ? (hoverKind == HitKind::Next ? 1.f : .7f) : .2f);
            canvas->Text(std::to_wstring(page + 1) + L" / " + std::to_wstring(pages), R(layout.page), 14 * s, 0xffffff, .8f,
                         false, WidgetTextAlign::Center);
        }
        // The ghost window paints the dragged item; the in-panel copy is only a
        // fallback for a ghost that could not be created.
        if (floating >= 0 && !ghost)
            DrawItem(items[static_cast<std::size_t>(floating)], static_cast<std::size_t>(floating), layout, s, true);
    }

template<class Visit> void LaunchpadWindow::Impl::VisitZoomTiles(Visit visit) const {
        const int smallCount = zoom.panelLayout.columns * zoom.panelLayout.rows;
        const int largeCount = zoom.screenLayout.columns * zoom.screenLayout.rows;
        const int smallFirst = zoom.smallPage * smallCount, largeFirst = zoom.largePage * largeCount;
        const float t = zoom.value;
        const auto draw = [&](int index) {
            if (index >= static_cast<int>(shown.size())) return;
            const bool inSmall = index >= smallFirst && index < smallFirst + smallCount;
            const bool inLarge = index >= largeFirst && index < largeFirst + largeCount;
            const auto reveal = [](float amount) {
                const float a = std::clamp((amount - .43f) / .57f, 0.f, 1.f);
                return a * a * (3 - 2 * a);
            };
            const float alpha = !inSmall ? reveal(t) : !inLarge ? reveal(1 - t) : 1.f;
            if (alpha < .005f) return;
            auto panelCell = Cell(zoom.panelLayout, std::max(0, index - smallFirst));
            auto screenCell = Cell(zoom.screenLayout, std::max(0, index - largeFirst));
            const auto project = [](WidgetRect cell, WidgetRect from, WidgetRect to) {
                return WidgetRect{to.x + (cell.x - from.x) * to.width / from.width,
                                  to.y + (cell.y - from.y) * to.height / from.height,
                                  cell.width * to.width / from.width, cell.height * to.height / from.height};
            };
            if (!inSmall) {
                panelCell = project(screenCell, zoom.screenLayout.grid, zoom.panelLayout.grid);
                // Unfold new rows below the last shared row. Projecting them
                // into the old grid made the two rows pass through each other.
                if (smallFirst == largeFirst && zoom.panelLayout.columns == zoom.screenLayout.columns) {
                    panelCell.y = zoom.panelLayout.grid.y + zoom.panelLayout.grid.height;
                    panelCell.height = 0;
                }
            }
            if (!inLarge) screenCell = project(panelCell, zoom.panelLayout.grid, zoom.screenLayout.grid);
            const auto cell = BlendRect(panelCell, screenCell, t);
            const float side = zoom.panelLayout.iconSide + (zoom.screenLayout.iconSide - zoom.panelLayout.iconSide) * t;
            const float icon = std::max(1.f, std::min({side, cell.width - 20, cell.height - LabelHeight - 14}));
            visit(shown[static_cast<std::size_t>(index)], cell, icon, alpha);
        };
        for (int i = smallFirst; i < smallFirst + smallCount; ++i) draw(i);
        for (int i = largeFirst; i < largeFirst + largeCount; ++i)
            if (i < smallFirst || i >= smallFirst + smallCount) draw(i);
    }

void LaunchpadWindow::Impl::DrawZoomGrid() {
        VisitZoomTiles([this](const dock::Entry& entry, WidgetRect cell, float icon, float alpha) {
            DrawTile(entry, cell, icon, icon, 1, alpha, false);
        });
    }

const dock::Entry* LaunchpadWindow::Impl::ZoomEntryAt(float x, float y) const {
        const dock::Entry* hit = nullptr;
        float strongest = .1f;
        VisitZoomTiles([&](const dock::Entry& entry, WidgetRect cell, float icon, float alpha) {
            if (alpha >= strongest && InsideTile(cell, icon, x, y)) {
                hit = &entry;
                strongest = alpha;
            }
        });
        return hit;
    }

void LaunchpadWindow::Impl::DrawItem(const dock::Entry& entry, std::size_t index, const Layout& layout, float s, bool floating) {
        const auto cell = Cell(layout, static_cast<int>(index));
        auto& m = motion[entry.path];
        float x = m.placed ? m.x.value : cell.x, y = m.placed ? m.y.value : cell.y;
        if (floating) { x = dragX - grabX; y = dragY - grabY; }
        const float base = IconSide(cell);
        const float icon = base * (m.placed ? m.scale.value : 1.f);
        DrawTile(entry, {x, y, cell.width, cell.height}, base, icon, s, floating ? 1.f : CollectionAlpha(), floating);
    }

void LaunchpadWindow::Impl::DrawPageSlide(const Layout& layout) {
        if (!canvas->PushClip(layout.grid)) return;
        const int first = static_cast<int>(std::floor(presentedPage));
        const int last = std::min(first + 1, Pages() - 1);
        for (int index = first; index <= last; ++index) {
            const auto items = PageAt(index);
            const float shift = (index - presentedPage) * layout.grid.width;
            for (std::size_t i = 0; i < items.size(); ++i) {
                auto cell = Cell(layout, static_cast<int>(i));
                cell.x += shift;
                if (cell.x + cell.width <= layout.grid.x || cell.x >= layout.grid.x + layout.grid.width) continue;
                const float icon = IconSide(cell);
                DrawTile(items[i], cell, icon, icon, 1, 1, false);
            }
        }
        canvas->PopClip();
    }

void LaunchpadWindow::Impl::DrawTile(const dock::Entry& entry, WidgetRect cell, float base, float icon, float s, float alpha, bool floating) {
        const float x = cell.x, y = cell.y;
        const float top = y + (cell.height - base - LabelHeight - 6) / 2 - (icon - base);
        const WidgetRect localIcon{x + (cell.width - icon) / 2, top, icon, icon};
        const auto iconRect = floating ? localIcon : MapCollectionRect(localIcon);
        if (entry.collection) {
            canvas->ControlBackground(iconRect, icon * .22f * s, entry.collectionId == dropCollectionId, alpha);
            const float inset = iconRect.width * .15f, gap = iconRect.width * .08f;
            const float side = (iconRect.width - inset * 2 - gap) / 2;
            const auto count = entry.previewPaths.empty() ? 4 : std::min<std::size_t>(4, entry.previewPaths.size());
            for (std::size_t i = 0; i < count; ++i) {
                const WidgetRect slot{iconRect.x + inset + (i % 2) * (side + gap),
                                      iconRect.y + inset + (i / 2) * (side + gap), side, side};
                const auto image = !entry.previewPaths.empty() && ports.icon ? ports.icon(entry.previewPaths[i]) : nullptr;
                if (image) canvas->ImageBitmap(image, slot, alpha);
                else canvas->Rounded(slot, side * .25f, 0xffffff, .42f * alpha);
            }
        } else if (const auto image = ports.icon ? ports.icon(entry.path) : nullptr) {
            canvas->ImageBitmap(image, iconRect, alpha);
        } else {
            canvas->Rounded(iconRect, icon * .22f * s, 0xffffff, .14f * alpha);
        }
        if (floating || (renaming && renameTile && entry.collection && entry.collectionId == renameId)) return;
        const auto label = FitText(*canvas, OrganizerWide(entry.name), (cell.width - 16) * s, LabelSize * s);
        canvas->Text(label, MapCollectionRect({x + 4, top + icon + 6, cell.width - 8, LabelHeight}), LabelSize * s,
                     0xffffff, .95f * alpha, false, WidgetTextAlign::Center);
    }

bool LaunchpadWindow::Impl::PaintZoom() {
        const auto& screen = zoom.screen;
        PositionSearch();
        if (!canvas->Begin(zoom.screenLayout.width, zoom.screenLayout.height, dpi)) return false;
        DrawContent();
        if (!canvas->Finish(animationSurface)) return false;
        const POINT at{screen.left, screen.top};
        const SIZE size{screen.right - screen.left, screen.bottom - screen.top};
        if (!animationSurface.Compose(window, at, size)) return false;
        IceMaterialParameters p{};
        p.size = sizeof(p);
        p.owner = window;
        p.lightForeground = 1;
        p.frosted = 1;
        p.opticalProfile = IceLaunchpadBackdropProfile;
        p.studioScope = glass_scope::Dock;
        p.lensOverride = 1;
        p.lensWidth = zoom.screenLayout.width;
        p.lensHeight = zoom.screenLayout.height;
        p.opacityEnabled = 1;
        p.opacity = zoom.value;
        SubmitMaterial(material, p, lastMaterial);
        return true;
    }

bool LaunchpadWindow::Impl::Paint(bool pageFrame) {
        const double traceStarted = dragDiagnostics.active || dragDiagnostics.finishPending ? ui_stall::Now() : 0;
        auto traceSample = ScopeExit([this, traceStarted] {
            if (traceStarted) RecordDragSample(DragSample::Paint, ui_stall::Now() - traceStarted);
        });
        if (!window || (!visible && !closing) || !canvas) return false;
        if (zoom.active) return PaintZoom();
        if (closing) return Compose(); // Async icon updates must not replace the frozen closing frame.
        // While the glass plays the opening, its content stays the picture taken at
        // Show: a re-render (an icon that finished loading, a hover) re-uploads the
        // whole panel to the glass mid-motion and the icons visibly shake. It
        // lands once the panel has settled.
        if (stage && presenceMoving && openingPainted) {
            dirty = true;
            return Compose();
        }
        double phaseStarted = traceStarted ? ui_stall::Now() : 0;
        if (!canvas->Begin(width, height, dpi)) return false;
        DrawContent();
        if (traceStarted) { dragDiagnostics.drawMs += ui_stall::Now() - phaseStarted; phaseStarted = ui_stall::Now(); }
        // Intermediate paging frames go straight to the window's DIB. Only
        // the settled/closing frame needs a separate copy for the glass.
        presentedOpacity = -1;
        transformed = false;
        reveal.Reset();
        if (pageFrame) return canvas->Finish(surface) && Compose();
        const bool finished = canvas->Finish(bitmap);
        if (traceStarted) { dragDiagnostics.readbackMs += ui_stall::Now() - phaseStarted; phaseStarted = ui_stall::Now(); }
        if (!finished) return false;
        if (collectionView && !compact) ClipRoundCorners(bitmap, Radius() * static_cast<float>(dpi) / 96);
        const bool uploaded = surface.Upload(bitmap);
        if (traceStarted) dragDiagnostics.uploadMs += ui_stall::Now() - phaseStarted;
        if (!uploaded) return false;
        ++bitmapGeneration;
        animationSource.reset();
        return Compose();
    }

bool LaunchpadWindow::Impl::Compose() {
        const double traceStarted = dragDiagnostics.active || dragDiagnostics.finishPending ? ui_stall::Now() : 0;
        auto traceSample = ScopeExit([this, traceStarted] {
            if (traceStarted) dragDiagnostics.composeMs += ui_stall::Now() - traceStarted;
        });
        if (!window || (!visible && !closing) || !surface.Width()) return false;
        if (pendingClose && closeStage) {
            // Closed mid-opening: start from the state the glass shows next refresh.
            pendingClose = false;
            const double ahead = timelineSprings.empty() ? 0 : RefreshMs();
            if (ahead > 0) TimelineState(ahead, spreadX, spreadY, presence);
            AimClose();
            BuildTimeline(true, ahead);
        }
        const float s = Scale();
        const RECT frame = Frame();
        const POINT origin{frame.left, frame.top};
        const SIZE size{frame.right - frame.left, frame.bottom - frame.top};
        const float alpha = std::clamp(presence.value * (Full() ? 1.f : 1.6f), 0.f, 1.f);
        // Never fully transparent while open: DWM skips composing an invisible
        // layered window, which would move its first-composition stall into the motion.
        const BYTE opacity = static_cast<BYTE>(std::max(visible ? 1L : 0L, std::lround(alpha * 255)));
        // The frame (and its glass) spreads per axis; the content keeps its
        // proportions at the smaller scale, centred in the frame.
        const float frameWidth = width * SpreadX(), frameHeight = height * SpreadY();
        const float offsetX = (frameWidth - width * s) / 2, offsetY = (frameHeight - height * s) / 2;
        const bool full = std::abs(SpreadX() - 1) < .0005f && std::abs(SpreadY() - 1) < .0005f;
        // Staged opening: the glass presents the panel and its content as one
        // picture (see `stage`). The window holds still at its final rect with
        // a near-invisible foreground; it takes over once the opening settles,
        // while the glass keeps drawing the same content for one more frame so
        // the two never leave a frame with neither.
        // The glass stays the only picture while open, too: handing back to the
        // foreground drew the content twice for a frame (a visible flash), so
        // the foreground stays near-invisible and only receives the pointer.
        // Should the glass drop out, the foreground shows again at once.
        if (stage && material.State() != WidgetMaterialState::Ready) {
            stage = stageForeground = false;
            if (Full()) glassMix.Snap(backdrop = 0);
            timeline.clear();
            timelineSprings.clear();
        }
        const bool staging = stage && visible && !closing;
        bool glassContent = staging || stageHandoff;
        if (staging) {
            const POINT at{final.left, final.top};
            const SIZE finalSize{final.right - final.left, final.bottom - final.top};
            // Recompose (still near-invisible) only when the pixels changed, so
            // the pointer hit-tests the current content.
            if (!stageForeground || (!Full() && composedGeneration != bitmapGeneration)) {
                if (!ComposeHitSurface(at, finalSize)) return false;
                composedGeneration = bitmapGeneration;
            }
            stageForeground = true;
            if (!presenceMoving && !timeline.empty()) { timeline.clear(); timelineSprings.clear(); }
        } else if (closeStage) {  // from Hide()'s own last paint on
            glassContent = true;
            // Frame 0: the glass draws the content too; from frame 1 on only the glass.
            if (closeStageFrames++ == 1) {
                const POINT at{final.left, final.top};
                const SIZE finalSize{final.right - final.left, final.bottom - final.top};
                // Closing: let the pointer through to what lies beneath.
                if (!surface.Compose(window, at, finalSize, {}, 1)) return false;
            }
        } else if (stageHandoff) {
            stageHandoff = glassContent = false;  // the foreground already shows it
        } else if (Full()) {
            // Use the monitor-sized DIB for cold starts. Until the glass is
            // ready a dim veil separates the opening grid from desktop icons.
            // Never overwrite the live paging DIB with a retained page.
            const int shade = slidingPage || collectionView || reducedMotion ? 0 : BackdropShade();
            const bool animateGrid = !slidingPage && !collectionView && !reducedMotion &&
                                     alpha > 0 && alpha < .999f;
            if (presentedOpacity != opacity || presentedShade != shade || (transformed && !animateGrid && !shade)) {
                if ((animateGrid || (shade && alpha > 0)) && bitmap.width == surface.Width() &&
                    bitmap.height == surface.Height() && !bitmap.pixels.empty()) {
                    auto pose = RevealPose();
                    pose.x *= dpi / 96.f;
                    pose.y *= dpi / 96.f;
                    reveal.Draw(bitmap, surface.Pixels(), pose, shade);
                    transformed = true;
                } else if (transformed) {
                    if (!surface.Upload(bitmap)) return false;
                    transformed = false;
                }
                if (!surface.Compose(window, origin, size, {}, opacity)) return false;
                presentedOpacity = opacity;
                presentedShade = shade;
            }
        } else if (!full) {
            if (!animationSource) animationSource = std::make_shared<const WidgetBitmap>(bitmap);
            if (!animationCanvas) animationCanvas = std::make_unique<WidgetCanvas>();
            // One fixed-size canvas for the whole motion (a frame-sized one was
            // reallocated every frame and halved the frame rate); only its
            // top-left frame-sized part is composed.
            if (!animationCanvas->Begin(width * MaxSpread, height * MaxSpread, dpi) ||
                !animationCanvas->ImageFrame(animationSource, {offsetX, offsetY, width * s, height * s}, 1, true) ||
                !animationCanvas->Finish(animationBitmap) || !animationSurface.Upload(animationBitmap) ||
                !animationSurface.Compose(window, origin, size, {}, opacity)) return false;
        } else if (!surface.Compose(window, origin, size, {}, opacity)) return false;
        if (!UsesGlass()) {
            if (material.State() != WidgetMaterialState::Detached) material.Detach();
            lastMaterial = {};
            return true;
        }
        IceMaterialParameters p;
        std::memset(&p, 0, sizeof(p));
        p.size = sizeof(p);
        p.owner = window;
        p.frosted = Full() || frosted;
        p.studioScope = lume::platform::windows::glass_scope::Dock; // Part of the Dock: one glass with it.
        // Frosted: exactly the desktop widgets' material profile, so the
        // launchpad and the widgets cannot drift apart. Liquid glass ignores
        // the profile.
        p.opticalProfile = Full() ? IceLaunchpadBackdropProfile : frosted ? 1 : 3;
        p.lightForeground = 1;
        p.cornerRadius = Radius() * std::min(s, 1.f);
        p.reducedMotion = reducedMotion;
        p.opacityEnabled = 1;
        p.opacity = alpha;
        // The glass itself does not move while an item is dragged, and the
        // pointer's contact point would make the engine re-render refraction on
        // every gap update. Keep the last material for the gesture -- except
        // when the glass also draws the content: then the grid moving apart must
        // reach it, so only the contact point stays put.
        if (dragged >= 0 && !glassContent) return true;
        if (dragged >= 0) { p.contactX = lastMaterial.contactX; p.contactY = lastMaterial.contactY; }
        else if (!Full()) MaterialContact(window, frameWidth, frameHeight, dpi, p.contactX, p.contactY);
        if (glassContent) {
            // The lens and content, in DIP from the final window's client origin;
            // settled, exactly the window and its foreground pixels.
            const bool settled = !presenceMoving && !closing;
            const float sink = settled ? 0.f : Sink(SpreadX());
            p.lensOverride = 1;
            p.lensX = settled ? 0.f : (width - frameWidth) / 2;
            p.lensY = settled ? 0.f : (height - frameHeight) / 2 + sink;
            p.lensWidth = settled ? width : frameWidth;
            p.lensHeight = settled ? height : frameHeight;
            p.contentEnabled = 1;
            p.contentX = settled ? 0.f : offsetX;
            p.contentY = settled ? 0.f : offsetY;
            p.contentWidth = settled ? width : width * s;
            p.contentHeight = settled ? height : height * s;
            p.contentPixels = bitmap.pixels.data();
            p.contentPixelWidth = bitmap.width;
            p.contentPixelHeight = bitmap.height;
            p.contentGeneration = bitmapGeneration;
            if (!timeline.empty()) {
                // The glass follows the timeline; these fields stay at its first
                // frame, so this call repeats unchanged instead of every frame.
                const auto& k = timeline.front();
                p.lensX = k.lensX; p.lensY = k.lensY; p.lensWidth = k.lensWidth; p.lensHeight = k.lensHeight;
                p.contentX = k.contentX; p.contentY = k.contentY; p.contentWidth = k.contentWidth; p.contentHeight = k.contentHeight;
                p.opacity = k.opacity;
                p.cornerRadius = k.cornerRadius;
                p.panelCount = k.panelCount;
                std::copy(k.panels, k.panels + 8, p.panels);
                p.timeline = timeline.data();
                p.timelineCount = static_cast<std::uint32_t>(timeline.size());
                p.timelineStepMs = TimelineStepMs;
                p.timelineStart = timelineStart;
            }
        }
        if (Full()) {
            if (!glassContent) p.opacity = backdrop * std::min(1.f, alpha * 1.12f);
            p.lensOverride = 1;
            p.lensX = (final.left - (glassContent ? final.left : frame.left)) * 96.f / dpi;
            p.lensY = (final.top - (glassContent ? final.top : frame.top)) * 96.f / dpi;
            p.lensWidth = width;
            p.lensHeight = height;
        }
        SubmitMaterial(material, p, lastMaterial);
        return true;
    }

bool LaunchpadWindow::Impl::CanSlidePage() const {
        return Full() && !collectionView && !renaming && !reducedMotion &&
            !presenceMoving && !zoom.active && dragged < 0;
    }

void LaunchpadWindow::Impl::EndPageSlide() {
        slidingPage = pageHandoff = false;
        wheelSettleAt = {};
        wheelRemainder = 0;
    }

void LaunchpadWindow::Impl::MovePage(float target, ui::MotionValue::TimePoint now, ui::MotionValue::Duration duration) {
        if (!slidingPage) {
            slidingPage = true;
            // Leave the glass backdrop stationary; only the foreground grid
            // moves. Transfer the old grid at the same position first.
            pageHandoff = (stage && stageForeground) || stageHandoff;
            stage = stageForeground = stageHandoff = false;
        }
        if (pageSlide.Target() != target || !pageSlide.Initialized()) {
            pageSlide.Snap(presentedPage);
            pageSlide.Retarget(target, now, duration);
        }
        hover = -1;
        hoverKind = HitKind::None;
        Animate();
    }

void LaunchpadWindow::Impl::SelectPage(int next) {
        if (next == page) return;
        page = next;
        if (ports.pageChanged) ports.pageChanged();
    }

void LaunchpadWindow::Impl::Turn(int delta) {
        if (!visible || renaming) return;
        if (zoom.active) { EndZoom(); Paint(); }
        const int next = std::clamp(page + delta, 0, Pages() - 1);
        if (next == page) return;
        if (CanSlidePage()) {
            if (!slidingPage) { presentedPage = static_cast<float>(page); pageSlide.Snap(presentedPage); }
            wheelSettleAt = {};
            MovePage(static_cast<float>(next), ui::MotionValue::Clock::now(), PageSlideTime);
            SelectPage(next);
            return;
        }
        EndPageSlide();
        SelectPage(next);
        hover = -1;
        // The new page slides in from the side it came from.
        const auto layout = CurrentLayout();
        const auto items = CurrentPage();
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (IsDragged(items[i])) continue;
            const auto cell = Cell(layout, static_cast<int>(i));
            auto& m = motion[items[i].path];
            m.x = {cell.x + (reducedMotion ? 0.f : (delta > 0 ? 1.f : -1.f) * layout.grid.width * .35f), 0};
            m.y = {cell.y, 0};
            m.scale = {reducedMotion ? 1.f : .9f, 0};
            m.placed = true;
        }
        Animate();
        Paint();
    }

void LaunchpadWindow::Impl::ScrollPages(int delta) {
        if (!visible || renaming || !delta || Pages() < 2) return;
        if (!CanSlidePage()) {
            wheelRemainder += delta;
            const int turns = wheelRemainder / WHEEL_DELTA;
            const int remainder = wheelRemainder % WHEEL_DELTA;
            if (turns) Turn(turns);
            wheelRemainder = remainder;
            return;
        }
        if (wheelSettleAt == ui::MotionValue::TimePoint{} && delta % WHEEL_DELTA == 0) {
            Turn(delta / WHEEL_DELTA);
            return;
        }
        const auto now = ui::MotionValue::Clock::now();
        if (!slidingPage) { presentedPage = static_cast<float>(page); pageSlide.Snap(presentedPage); }
        const float target = std::clamp((wheelSettleAt == ui::MotionValue::TimePoint{} ? presentedPage : pageSlide.Target()) +
            static_cast<float>(delta) / WHEEL_DELTA, 0.f, static_cast<float>(Pages() - 1));
        wheelSettleAt = now + WheelIdleTime;
        MovePage(target, now, WheelFollowTime);
        SelectPage(static_cast<int>(std::lround(target)));
    }

bool LaunchpadWindow::Impl::DrawPagingFrame() {
        AdvanceBackdrop();
        const auto now = ui::MotionValue::Clock::now();
        if (std::exchange(pageHandoff, false)) {
            const float target = pageSlide.Target();
            if (Paint(true)) {
                pageSlide.Snap(presentedPage);
                pageSlide.Retarget(target, ui::MotionValue::Clock::now(),
                    wheelSettleAt == ui::MotionValue::TimePoint{} ? PageSlideTime : WheelFollowTime);
                dirty = false;
                return true;
            }
            EndPageSlide();
            dirty = true;
            return false;
        }
        if (wheelSettleAt != ui::MotionValue::TimePoint{} && now >= wheelSettleAt) {
            wheelSettleAt = {};
            MovePage(static_cast<float>(page), now, PageSlideTime);
        }
        if (!pageSlide.Active(now) && wheelSettleAt == ui::MotionValue::TimePoint{}) {
            EndPageSlide();
            motion.clear();
            dirty = true;
            return false;
        }
        const float next = pageSlide.Value(now);
        if (next == presentedPage && !dirty) return true;
        const float previous = std::exchange(presentedPage, next);
        if (Paint(true)) { dirty = false; return true; }
        presentedPage = previous;
        EndPageSlide();
        dirty = true;
        return false;
    }

void LaunchpadWindow::Impl::EdgeTurn() {
        const auto layout = CurrentLayout();
        const int direction = dragX < layout.grid.x + EdgeBand ? -1 : dragX > layout.grid.x + layout.grid.width - EdgeBand ? 1 : 0;
        if (direction != edgeDirection) { edgeDirection = direction; edgeSince = GetTickCount64(); return; }
        if (!direction || GetTickCount64() - edgeSince < EdgeDwellMs) return;
        edgeSince = GetTickCount64();
        const int before = page;
        Turn(direction);
        if (page != before) UpdateDrop();
    }

void LaunchpadWindow::Impl::UpdateDrop() {
        const double traceStarted = dragDiagnostics.active ? ui_stall::Now() : 0;
        auto traceSample = ScopeExit([this, traceStarted] {
            if (traceStarted) RecordDragSample(DragSample::DropUpdate, ui_stall::Now() - traceStarted);
        });
        const auto layout = CurrentLayout();
        const auto entries = CurrentPage();
        std::string under;
        if (!collectionView && dragged >= 0 && static_cast<std::size_t>(dragged) < shown.size() &&
            !shown[static_cast<std::size_t>(dragged)].collection) {
            const auto hit = Hit(layout, entries.size(), page, Pages(), dragX, dragY, false);
            if (hit.kind == HitKind::Item && hit.index >= 0 &&
                static_cast<std::size_t>(hit.index) < entries.size() && entries[static_cast<std::size_t>(hit.index)].collection)
                under = entries[static_cast<std::size_t>(hit.index)].collectionId;
        }
        if (!under.empty()) {
            // Do not open an insertion gap for a collection target. The gap
            // moves the collection tile away from the pointer, so the release
            // would miss it; keep the grid still and let the tile itself show
            // the drop highlight.
            const bool changed = drop != dragged || dropCollectionId != under;
            drop = dragged;
            if (changed) {
                if (dragDiagnostics.active) ++dragDiagnostics.dropChanges;
                RebuildPreview();
                dropCollectionId = under;
                Animate();
                dirty = true;
            }
            return;
        }
        if (!dropCollectionId.empty()) {
            if (dragDiagnostics.active) ++dragDiagnostics.dropChanges;
            dropCollectionId.clear();
            dirty = true;
        }
        int best = 0;
        float bestDistance = 1e9f;
        const int pageSize = std::max(1, layout.columns * layout.rows);
        for (int i = 0; i < pageSize; ++i) {
            const auto cell = Cell(layout, i);
            const float dx = cell.x + cell.width / 2 - dragX, dy = cell.y + cell.height / 2 - dragY;
            const float distance = dx * dx + dy * dy;
            if (distance < bestDistance) { bestDistance = distance; best = i; }
        }
        const int next = std::min(page * pageSize + best, static_cast<int>(shown.size()) - 1);
        if (next != drop) {
            if (dragDiagnostics.active) ++dragDiagnostics.dropChanges;
            drop = next;
            RebuildPreview();
            dirty = true;
            Animate();
        }
    }

void LaunchpadWindow::Impl::BeginDrag(float x, float y) {
        EndPageSlide();
        StartDragDiagnostics();
        dragged = pressed;
        drop = pressed;
        previewOrder.clear();
        const auto layout = CurrentLayout();
        const auto cell = Cell(layout, pressed % PageSize());
        auto& m = motion[shown[static_cast<std::size_t>(pressed)].path];
        grabX = x - (m.placed ? m.x.value : cell.x);
        grabY = y - (m.placed ? m.y.value : cell.y);
        dragX = x;
        dragY = y;
        edgeDirection = 0;
        // The pointer's icon takes over from the grid; the panel only keeps the
        // insertion gap, so it no longer renders the floating copy.
        const bool ghostPresented = PresentGhost();
        if (ghostPresented) MoveGhost();
        dragDiagnostics.ghostPresented = ghostPresented && ghostPlaced;
        Animate();
        Paint();
    }

bool LaunchpadWindow::Impl::DragOutOfCollection() {
        if (dragged < 0 || !ports.removeFromCollection) return false;
        const auto entry = shown[static_cast<std::size_t>(dragged)];
        const auto oldCell = Cell(CurrentLayout(), dragged % PageSize());
        const float oldLeft = dragX - grabX, oldTop = dragY - grabY;
        // Retire indices before a callback refreshes/saves the collection.
        const int previousDrag = dragged, previousDrop = drop;
        dragged = drop = -1;
        if (!ports.removeFromCollection(entry)) {
            dragged = previousDrag; drop = previousDrop;
            return false;
        }
        FinishCollectionClose();
        const auto found = std::find_if(shown.begin(), shown.end(), [&](const auto& value) { return value.path == entry.path; });
        if (found == shown.end()) { pressed = -1; HideGhost(); if (GetCapture() == window) ReleaseCapture(); return true; }
        dragged = pressed = drop = static_cast<int>(found - shown.begin());
        previewOrder.clear();
        page = dragged / PageSize();
        const auto cell = Cell(CurrentLayout(), dragged % PageSize());
        grabX = dragX - (oldLeft + (oldCell.width - cell.width) / 2);
        grabY = dragY - (oldTop + (oldCell.height - cell.height) / 2);
        dropCollectionId.clear(); edgeDirection = 0;
        UpdateDrop(); Animate();
        return true;
    }

void LaunchpadWindow::Impl::EndDrag(bool commit, const char* outcome) {
        if (dragged < 0) return;
        HideGhost();
        dirty = true;
        const int from = dragged, to = drop;
        const auto source = shown[static_cast<std::size_t>(from)];
        const auto targetCollection = dropCollectionId;
        auto preview = std::move(previewOrder);
        // Land from where it was released.
        auto& m = motion[shown[static_cast<std::size_t>(from)].path];
        m.x = {dragX - grabX, 0};
        m.y = {dragY - grabY, 0};
        dragged = drop = -1;
        const auto entries = CurrentPage();
        const auto under = Hit(CurrentLayout(), entries.size(), page, Pages(), dragX, dragY, false);
        if (commit && !collectionView && !targetCollection.empty() && !source.collection && ports.moveIntoCollection) {
            ports.moveIntoCollection(source, targetCollection);
            dropCollectionId.clear(); Animate();
            FinishDragDiagnostics(outcome);
            return;
        }
        if (commit && !collectionView && under.kind == HitKind::Item && under.index >= 0 &&
            static_cast<std::size_t>(under.index) < entries.size() &&
            static_cast<std::size_t>(from) < shown.size()) {
            const auto target = entries[static_cast<std::size_t>(under.index)];
            if (!source.collection && target.collection && ports.moveIntoCollection &&
                ports.moveIntoCollection(source, target.collectionId)) {
                dropCollectionId.clear();
                Animate();
                FinishDragDiagnostics(outcome);
                return;
            }
        }
        if (commit && to >= 0 && to != from && preview.size() == shown.size()) {
            std::vector<std::string> order;
            std::vector<dock::Entry> arranged;
            order.reserve(preview.size());
            arranged.reserve(preview.size());
            for (const auto index : preview) {
                order.push_back(shown[index].path);
                arranged.push_back(std::move(shown[index]));
            }
            all = std::move(arranged);
            Filter();
            if (ports.arrange) ports.arrange(std::move(order));
        }
        dropCollectionId.clear();
        Animate();
        FinishDragDiagnostics(outcome);
    }

bool LaunchpadWindow::Impl::PrepareSearch() {
        if (search) {
            preparingSearch = true;
            SetWindowTextW(search, OrganizerWide(query).c_str());
            preparingSearch = false;
            SetWindowLongPtrW(search, GWL_STYLE, GetWindowLongPtrW(search, GWL_STYLE) & ~(ES_CENTER | ES_RIGHT));
            searchDpi = 0;
            PositionSearch();
            return PresentSearch();
        }
        search = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_LAYERED, L"EDIT", L"", WS_POPUP | ES_AUTOHSCROLL, 0, 0, 1, 1,
                                 window, nullptr, instance, nullptr);
        if (!search) return false;
        window_layer::Register(search,window_layer::Kind::Popup,window);
        if (!direct_write_edit::Attach(search)) { DestroyWindow(search); search = nullptr; return false; }
        SetPropW(search, L"IceLaunchpadSearch", reinterpret_cast<HANDLE>(this));
        searchProcedure = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(search, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(SearchProcedure)));
        SendMessageW(search, EM_SETLIMITTEXT, 120, 0);
        PositionSearch();
        if (!PresentSearch()) { DestroySearch(); return false; }
        return true;
    }

bool LaunchpadWindow::Impl::BeginSearch() {
        if ((collectionView && compact) || collectionClosing) return true;
        if (window) KillTimer(window, SearchTimer);
        searchTimerPending = false;
        if (searchShown) return true;
        if (searchMasked && search) {
            // Already shown and focused: reveal its pixels and drop the panel's copy.
            searchMasked = false;
            if (!PresentSearch()) return false;
            searchShown = true;
            if (GetFocus() != search) SetFocus(search);
            if (!Paint()) { searchShown = false; ShowWindow(search, SW_HIDE); return false; }
            return true;
        }
        if (!search && !PrepareSearch()) return false;
        PositionSearch();
        if (!typed.empty()) {
            preparingSearch = true;
            const bool set = SetWindowTextW(search, typed.c_str()) != FALSE;
            preparingSearch = false;
            if (!set) return false;
            query = OrganizerUtf8(typed);
            page = 0;
            Filter();
            if (!PresentSearch()) return false;
        }
        // Use the same native raster for the final animation frame and the
        // live EDIT. It takes over when the panel settles, even during hover.
        typed.clear();
        if (!PresentSearch()) return false;
        ShowWindow(search, SW_SHOW);
        SetFocus(search);
        searchShown = true;
        if (!Paint()) { searchShown = searchMasked = false; ShowWindow(search, SW_HIDE); return false; }
        const auto length = GetWindowTextLengthW(search);
        SendMessageW(search, EM_SETSEL, length, length);
        return true;
    }

void LaunchpadWindow::Impl::FreezeSearch() {
        if (window) KillTimer(window, SearchTimer);
        searchTimerPending = false;
        if (!search || (!searchShown && !searchMasked)) return;
        searchMasked = false;
        PresentSearch();
        searchShown = searchMasked = false;
        ShowWindow(search, SW_HIDE);
        KillTimer(search, CaretTimer);
        caretInterval = 0;
    }

void LaunchpadWindow::Impl::DestroySearch() {
        if (window) KillTimer(window, SearchTimer);
        searchTimerPending = false;
        const auto old = search;
        search = nullptr;
        if (old && IsWindow(old)) { KillTimer(old, CaretTimer); DestroyWindow(old); }
        if (font) { DeleteObject(font); font = nullptr; }
        searchDpi = 0;
        caretInterval = 0;
        searchPaintPending = false;
        searchPainting = false;
        searchShown = searchMasked = false;
        preparingSearch = false;
        searchBlack.reset();
        searchWhite.reset();
        searchWidth = searchHeight = 0;
        searchFrame.reset();
        composing = false;
    }

void LaunchpadWindow::Impl::PositionSearch() {
        if (!search || !window) return;
        const auto layout = PresentedLayout();
        const float scale = static_cast<float>(dpi) / 96;
        const auto field = renaming && collectionView ? TitleField() : layout.search;
        const WidgetRect r = renaming && collectionView && !compact ? WidgetRect{field.x + 4, field.y, field.width - 8, field.height}
                            : compact ? WidgetRect{layout.search.x, layout.search.y + 2, layout.search.width, layout.search.height - 4}
                                    : SearchTextArea(layout.search);
        const auto& at = zoom.active ? zoom.screen : final;
        SetWindowPos(search, nullptr, at.left + static_cast<int>(r.x * scale), at.top + static_cast<int>(r.y * scale),
                     static_cast<int>(r.width * scale), static_cast<int>(r.height * scale), SWP_NOACTIVATE | SWP_NOZORDER);
        if (searchDpi != dpi) {
            searchDpi = dpi;
            const auto replacement = CreateFontW(-MulDiv(compact || (renaming && collectionView) ? 17 : 14, static_cast<int>(dpi), 96), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                                                 DEFAULT_PITCH, ui_font::Family(L"搜索"));
            if (replacement) {
                SendMessageW(search, WM_SETFONT, reinterpret_cast<WPARAM>(replacement), FALSE);
                if (font) DeleteObject(font);
                font = replacement;
            }
        }
        if (searchShown && !zoom.active) RequestSearchPaint();
    }

void LaunchpadWindow::Impl::RequestSearchPaint(bool resetCaret) {
        if (!search || (!searchShown && !searchMasked) || searchPainting) return;
        if (resetCaret) caretVisible = true;
        if (!searchPaintPending) searchPaintPending = PostMessageW(search, PresentSearchMessage, 0, 0) != FALSE;
    }

bool LaunchpadWindow::Impl::SearchInPanel() const { return (!collectionView || !compact) && !renaming; }

bool LaunchpadWindow::Impl::PresentSearch() {
        if (!search || searchPainting) return false;
        RECT rect{};
        GetClientRect(search, &rect);
        const int w = rect.right, h = rect.bottom;
        if (w <= 0 || h <= 0) return false;
        if (!searchBlack || !searchWhite || searchWidth != w || searchHeight != h) {
            searchBlack = std::make_unique<Dib>(w, h);
            searchWhite = std::make_unique<Dib>(w, h);
            if (!searchBlack->pixels || !searchWhite->pixels) return false;
            searchWidth = w;
            searchHeight = h;
        }
        auto& black = *searchBlack;
        auto& white = *searchWhite;
        const bool focused = GetFocus() == search && !composing;
        const auto blink = GetCaretBlinkTime();
        const UINT interval = focused && blink && blink != INFINITE ? std::max(250u, blink) : 0;
        if (interval != caretInterval) {
            KillTimer(search, CaretTimer);
            caretInterval = interval;
            caretVisible = true;
            if (interval) SetTimer(search, CaretTimer, interval, nullptr);
        }
        searchPainting = true;
        // Foreground alpha is derived from black and white WM_PRINTCLIENT passes.
        for (int pass = 0; pass < 2; ++pass) {
            auto& dib = pass ? white : black;
            matte = pass ? RGB(255, 255, 255) : RGB(0, 0, 0);
            FillRect(dib.dc, &rect, static_cast<HBRUSH>(GetStockObject(pass ? WHITE_BRUSH : BLACK_BRUSH)));
            CallWindowProcW(searchProcedure, search, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dib.dc), PRF_CLIENT | PRF_ERASEBKGND);
            if (!renaming && !GetWindowTextLengthW(search) && !composing) {
                RECT text{};
                SendMessageW(search, EM_GETRECT, 0, reinterpret_cast<LPARAM>(&text));
                text.top = rect.top;
                text.bottom = rect.bottom;
                const BYTE channel = pass ? 255 : 189;
                direct_write::Style style;
                style.size = 14.f * static_cast<float>(dpi) / 96.f;
                direct_write::Draw(dib.dc, SearchPlaceholder(), text, RGB(channel, channel, channel), style);
            }
            GUITHREADINFO caret{};
            caret.cbSize = sizeof(caret);
            if (focused && caretVisible && GetGUIThreadInfo(GetCurrentThreadId(), &caret) && caret.hwndCaret == search)
                FillRect(dib.dc, &caret.rcCaret, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
        }
        searchPainting = false;
        GdiFlush();
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const auto index = static_cast<std::size_t>(y) * w + x;
                const auto b = black.pixels[index], wh = white.pixels[index];
                int alpha = 0;
                for (const int shift : {0, 8, 16})
                    alpha = std::max(alpha, 255 - static_cast<int>((wh >> shift) & 255) + static_cast<int>((b >> shift) & 255));
                alpha = std::clamp(alpha, 0, 255);
                auto pixel = static_cast<std::uint32_t>(alpha) << 24;
                for (const int shift : {0, 8, 16})
                    pixel |= static_cast<std::uint32_t>(std::min(static_cast<int>((b >> shift) & 255), alpha)) << shift;
                // Empty pixels must still accept mouse selection and focus.
                if (!(pixel >> 24)) pixel = 0x01000000u;
                black.pixels[index] = pixel;
            }
        POINT origin{};
        SIZE size{w, h};
        auto frame = std::make_shared<WidgetBitmap>();
        frame->width = static_cast<unsigned>(w); frame->height = static_cast<unsigned>(h);
        frame->pixels.assign(black.pixels, black.pixels + static_cast<std::size_t>(w) * h);
        if (searchMasked || SearchInPanel()) {
            // The panel draws this raster; the EDIT stays blank but hit-testable.
            if (!searchFrame || searchFrame->pixels != frame->pixels) {
                dirty = true;
                // At rest nothing else repaints: one frame of the clock does.
                if (visible && !presenceMoving && window) Animate();
            }
            std::fill(black.pixels, black.pixels + static_cast<std::size_t>(w) * h, 0x01000000u);
        }
        searchFrame = std::move(frame);
        presentedText = SearchText();
        BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        return UpdateLayeredWindow(search, nullptr, nullptr, &size, black.dc, &origin, 0, &blend, ULW_ALPHA) != FALSE;
    }
}  // namespace lume::platform::windows
