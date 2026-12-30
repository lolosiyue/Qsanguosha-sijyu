#include "room-layout-engine.h"

#include "photo-layout-fit.h"
#include "seat-ring-table.h"

#include <QtGlobal>
#include <Qt>
#include <QtMath>
#include <cmath>

namespace RoomLayoutEngine
{
namespace
{
bool selectSeatRegions(const Input &input, const int *&regions, bool &pkMode)
{
    if (input.photoCount < 1 || input.photoCount > 19)
        return false;
    if (!input.gameStarted || input.mode == Mode::Regular) {
        regions = SeatRingTable::regularSeatRegions[input.photoCount - 1];
        pkMode = false;
        return true;
    }
    if (input.mode == Mode::Hulao || input.mode == Mode::Boss) {
        if (input.photoCount > 3 || input.selfSeat < 1 || input.selfSeat > 4)
            return false;
        regions = SeatRingTable::hulaoSeatRegions[input.selfSeat - 1];
        pkMode = true;
        return true;
    }
    if (input.mode == Mode::ThreeVThree) {
        if (input.photoCount > 5 || input.selfSeat < 1 || input.selfSeat > 6)
            return false;
        regions = SeatRingTable::threeVThreeSeatRegions[(input.selfSeat - 1) % 3];
        pkMode = true;
        return true;
    }
    return false;
}

QPointF disperse(const QRectF &region, bool horizontal, int align,
                 int count, double photoWidth, double photoHeight,
                 double horizontalGap, double verticalGap, int index)
{
    double stepX = 0.0;
    double stepY = 0.0;
    if (horizontal) {
        stepX = qMax(photoWidth + horizontalGap, region.width() / count);
    } else {
        const double minStepY = verticalGap + photoHeight;
        const double maxStepY = count > 1 ? region.height() / count : minStepY;
        stepY = qMax(minStepY, maxStepY);
    }

    double startX = 0.0;
    double startY = 0.0;
    const int alignLeft = Qt::AlignLeft;
    const int alignRight = Qt::AlignRight;
    const int alignHCenter = Qt::AlignHCenter;
    const int alignTop = Qt::AlignTop;
    const int alignBottom = Qt::AlignBottom;
    const int alignVCenter = Qt::AlignVCenter;
    const int horizontalMask = Qt::AlignHorizontal_Mask;
    const int verticalMask = Qt::AlignVertical_Mask;
    switch (align & verticalMask) {
    case alignTop: startY = region.top() + photoHeight / 2.0; break;
    case alignBottom: startY = region.bottom() - photoHeight / 2.0 - stepY * (count - 1); break;
    case alignVCenter: startY = region.center().y() - stepY * (count - 1) / 2.0; break;
    default: break;
    }
    switch (align & horizontalMask) {
    case alignLeft: startX = region.left() + photoWidth / 2.0; break;
    case alignRight: startX = region.right() - photoWidth / 2.0 - stepX * (count - 1); break;
    case alignHCenter: startX = region.center().x() - stepX * (count - 1) / 2.0; break;
    default: break;
    }
    return QPointF(startX + stepX * index, startY + stepY * index);
}
}

Result compute(const Input &input)
{
    Result result;
    if (input.clampScene && (input.viewport.width() <= 0.0 || input.viewport.height() <= 0.0))
        return result;

    result.valid = true;
    result.sceneRect = input.viewport;
    if (input.clampScene && input.viewport.width() > 0.0 && input.viewport.height() > 0.0) {
        const double width = input.viewport.width();
        const double height = input.viewport.height();
        const double minimumScale = qMax(input.minimumSceneSize.width() / width,
                                         input.minimumSceneSize.height() / height);
        double scale = qMax(minimumScale, 1.0);
        if (input.maximumSceneSize.isValid()) {
            const double maximumScale = qMin(input.maximumSceneSize.width() / width,
                                             input.maximumSceneSize.height() / height);
            scale = qMax(minimumScale, qMin(1.0, maximumScale));
        }
        result.sceneScale = scale;
        if (!qFuzzyCompare(scale, 1.0) || !qFuzzyIsNull(input.viewport.left())
            || !qFuzzyIsNull(input.viewport.top())) {
            result.sceneRect = QRectF(0.0, 0.0, width * scale, height * scale);
        }
    }

    QRectF display = result.sceneRect;
    const int scenePadding = input.skin.scenePadding;
    display.moveLeft(display.x() + scenePadding);
    display.moveTop(display.y() + scenePadding);
    display.setWidth(display.width() - scenePadding * 2);
    display.setHeight(display.height() - scenePadding * 2);
    result.displayRect = display;

    result.dashboardRect = QRectF(display.x(), display.height() - input.dashboardHeight,
                                  display.width(), input.dashboardHeight);
    const double infoWidth = display.width() * input.skin.infoPlaneWidthPercentage;
    result.infoRect = QRectF(display.right() - infoWidth,
                             display.top() + input.skin.roleBoxHeight,
                             infoWidth,
                             display.bottom() - input.avatarSceneHeight - input.skin.chatTextBoxHeight
                                 - (display.top() + input.skin.roleBoxHeight));
    result.roleBoxPosition = QPointF(result.infoRect.left(), display.top());
    result.logRect = QRectF(result.infoRect.topLeft(),
                            QSizeF(result.infoRect.width(), result.infoRect.height()
                                   * input.skin.logBoxHeightPercentage));
    result.logSizeWithChat = QSize(static_cast<int>(result.infoRect.width()),
        static_cast<int>(result.infoRect.height() * input.skin.logBoxHeightPercentage));
    result.logSizeWithoutChat = QSize(static_cast<int>(result.infoRect.width()),
        static_cast<int>(result.infoRect.height()
            * (input.skin.logBoxHeightPercentage + input.skin.chatBoxHeightPercentage)
            + input.skin.chatTextBoxHeight));
    result.chatBoxPosition = QPointF(result.infoRect.left(), result.infoRect.bottom()
                                     - result.infoRect.height() * input.skin.chatBoxHeightPercentage);
    result.chatRect = QRectF(result.chatBoxPosition,
                             QSizeF(result.infoRect.width(), result.infoRect.bottom()
                                    - result.chatBoxPosition.y()));
    result.chatEditPosition = QPointF(result.infoRect.left(), result.infoRect.bottom());
    result.chatEditSize = QSizeF(result.infoRect.width() - input.chatButtonSize.width(),
                                 input.skin.chatTextBoxHeight);
    result.chatButtonPosition = QPointF(result.infoRect.right() - input.chatButtonSize.width(),
        result.chatEditPosition.y() + (input.skin.chatTextBoxHeight - input.chatButtonSize.height()) / 2.0);

    int padding = input.skin.scenePadding;
    padding += input.skin.photoRoomPadding;
    result.selfBoxPosition = QPointF(result.infoRect.left() - padding - input.selfBoxSize.width(),
        result.sceneRect.height() - padding - input.selfBoxSize.height()
            - input.skin.dashboardNormalHeight - input.skin.dashboardFloatingAreaHeight);
    result.enemyBoxPosition = QPointF(padding * 2, padding * 2);
    result.backgroundSize = QSize(static_cast<int>(display.width()), static_cast<int>(display.height()));
    result.backgroundTableHeight = static_cast<int>(result.backgroundSize.height()
        - input.skin.photoDashboardPadding);
    result.timerPosition = QPointF(result.sceneRect.width() * 0.77, -1.0);

    const int tablePad = static_cast<int>(input.skin.scenePadding + input.skin.photoRoomPadding);
    // Preserve legacy integer truncation after QRectF-derived values enter int locals.
    result.tableWidth = static_cast<int>(result.infoRect.left() - tablePad * 2);
    result.tableHeight = static_cast<int>(result.sceneRect.height() - tablePad * 2
                                          - input.dashboardHeight * input.uiScale);
    if (input.gameStarted && (input.mode == Mode::Hulao || input.mode == Mode::ThreeVThree))
        result.tableHeight -= input.skin.photoVDistance;

    const int *seatRegions = 0;
    bool pkMode = false;
    if (!selectSeatRegions(input, seatRegions, pkMode))
        return result;

    PhotoLayoutFit::RegionCounts regionCounts = {{ 0, 0, 0, 0, 0, 0, 0, 0 }};
    for (int i = 0; i < input.photoCount; ++i)
        ++regionCounts[seatRegions[i]];

    if (input.smallPhotoSize.width() <= 0 || input.smallPhotoSize.height() <= 0
        || input.normalPhotoSize.width() <= 0 || input.normalPhotoSize.height() <= 0
        || input.bigPhotoSize.width() <= 0 || input.bigPhotoSize.height() <= 0)
        return result;
    result.seatsValid = true;

    const PhotoLayoutFit::LayoutDimensions smallDims = {
        static_cast<double>(input.smallPhotoSize.width()), static_cast<double>(input.smallPhotoSize.height()) };
    const PhotoLayoutFit::LayoutDimensions normal = {
        static_cast<double>(input.normalPhotoSize.width()), static_cast<double>(input.normalPhotoSize.height()) };
    const PhotoLayoutFit::LayoutDimensions big = {
        static_cast<double>(input.bigPhotoSize.width()), static_cast<double>(input.bigPhotoSize.height()) };
    const PhotoLayoutFit::Result fit = PhotoLayoutFit::choose(
        result.tableWidth / input.uiScale, result.tableHeight / input.uiScale, regionCounts,
        input.skin.photoHDistance, input.skin.photoVDistance, smallDims, normal, big);
    result.photoTier = fit.tier == PhotoLayoutFit::LayoutTier::Big ? PhotoTier::Big
        : fit.tier == PhotoLayoutFit::LayoutTier::Normal ? PhotoTier::Normal : PhotoTier::Small;
    result.photoScale = fit.scale * input.uiScale;
    result.photoBaseSize = result.photoTier == PhotoTier::Big ? input.bigPhotoSize
        : result.photoTier == PhotoTier::Normal ? input.normalPhotoSize : input.smallPhotoSize;

    const double photoWidth = result.photoBaseSize.width() * result.photoScale;
    const double photoHeight = result.photoBaseSize.height() * result.photoScale;
    const double hGap = input.skin.photoHDistance * result.photoScale;
    const double vGap = input.skin.photoVDistance * result.photoScale;
    const double col1 = photoWidth + hGap;
    const double col2 = result.tableWidth - col1;
    const double row1 = photoHeight + vGap;
    const double row2 = result.tableHeight;
    const QRectF seatAreas[8] = {
        QRectF(col2, tablePad, col1, row1), QRectF(col1, tablePad, col2 - col1, row1),
        QRectF(tablePad, tablePad, col1, row1), QRectF(col2, row1, col1, row2 - row1),
        QRectF(tablePad, row1, col1, row2 - row1), QRectF(col2, tablePad, col1, row2),
        QRectF(tablePad, tablePad, col1, row2), QRectF(tablePad, tablePad, col1 + col2, row1)
    };
    const int regularAlignments[8] = {
        Qt::AlignRight | Qt::AlignTop, Qt::AlignHCenter | Qt::AlignTop,
        Qt::AlignLeft | Qt::AlignTop, Qt::AlignRight | Qt::AlignVCenter,
        Qt::AlignLeft | Qt::AlignVCenter, Qt::AlignRight | Qt::AlignVCenter,
        Qt::AlignLeft | Qt::AlignVCenter, Qt::AlignHCenter | Qt::AlignTop
    };
    const int pkAlignments[8] = {
        Qt::AlignRight | Qt::AlignTop, Qt::AlignHCenter | Qt::AlignTop,
        Qt::AlignLeft | Qt::AlignTop, Qt::AlignRight | Qt::AlignBottom,
        Qt::AlignLeft | Qt::AlignBottom, Qt::AlignRight | Qt::AlignBottom,
        Qt::AlignLeft | Qt::AlignBottom, Qt::AlignHCenter | Qt::AlignTop
    };
    const bool horizontal[8] = { true, true, true, false, false, false, false, true };
    result.tableRect = QRectF(col1, row1, col2 - col1, row2 - row1);
    result.tableCenter = result.tableRect.center();
    QRect floating(0, 0, static_cast<int>(result.infoRect.left() - col1),
                   input.skin.dashboardFloatingAreaHeight);
    floating.moveBottomLeft(QPoint(static_cast<int>(result.tableRect.left()), 0));
    result.floatingArea = floating;
    result.discardPileSize = QSize(qMax(static_cast<int>(result.tableRect.width() / input.uiScale)
                                        - input.skin.discardPilePadding * 2,
                                        input.skin.discardPileMinWidth), input.skin.cardNormalHeight);

    QVector<int> ordered[8];
    for (int i = 0; i < input.photoCount; ++i) {
        const int region = seatRegions[i];
        if (region == 4 || region == 6)
            ordered[region].append(i);
        else
            ordered[region].prepend(i);
    }
    result.photos.resize(input.photoCount);
    for (int region = 0; region < 8; ++region) {
        const int count = ordered[region].size();
        for (int index = 0; index < count; ++index) {
            const int photoIndex = ordered[region][index];
            QRect photoFloating(0, 0, input.skin.photoHDistance, result.photoBaseSize.height());
            if (region == 0 || region == 3 || region == 5)
                photoFloating.moveRight(0);
            else
                photoFloating.moveLeft(result.photoBaseSize.width());
            PhotoPlacement &placement = result.photos[photoIndex];
            placement.region = region;
            placement.floatingArea = photoFloating;
            placement.position = disperse(seatAreas[region], horizontal[region],
                pkMode ? pkAlignments[region] : regularAlignments[region], count,
                photoWidth, photoHeight, hGap, vGap, index);
        }
    }
    return result;
}

namespace
{
bool validRect(const QRectF &rect)
{
    return rect.width() > 0.0 && rect.height() > 0.0
        && qIsFinite(rect.x()) && qIsFinite(rect.y())
        && qIsFinite(rect.width()) && qIsFinite(rect.height());
}

bool containsBounds(const QRectF &outer, const QRectF &inner)
{
    return inner.left() >= outer.left() && inner.top() >= outer.top()
        && inner.right() <= outer.right() && inner.bottom() <= outer.bottom();
}

// The same fold acceptance computeResponsive applies; a usable fold keeps the
// Book/Tabletop profiles ahead of the TV gate.
bool foldUsable(const ResponsiveInput &input)
{
    return (input.fold.separating
            || (input.fold.occluding && input.fold.bounds.width() > 0.0
                && input.fold.bounds.height() > 0.0))
        && input.fold.posture != FoldPosture::None
        && input.fold.bounds.width() >= 0.0 && input.fold.bounds.height() >= 0.0
        && containsBounds(input.stableRect, input.fold.bounds);
}

QRectF inset(const QRectF &rect, double amount)
{
    const double xInset = qMin(amount, rect.width() / 2.0);
    const double yInset = qMin(amount, rect.height() / 2.0);
    return rect.adjusted(xInset, yInset, -xInset, -yInset);
}

Profile chooseProfile(const ResponsiveInput &input, bool foldValid)
{
    if (foldValid)
        return input.fold.posture == FoldPosture::Book ? Profile::Book : Profile::Tabletop;

    const QRectF &basis = input.stableRect;
    // Ten-foot sessions serve a couch: BP on plus a landscape viewport of at
    // least 1280x720 selects the TV profile; smaller, portrait or folded
    // windows keep the existing responsive hierarchy untouched.
    if (selectsTenFoot(input))
        return Profile::TenFoot;

    const bool wasExpanded = input.hasPreviousProfile
        && input.previousProfile == Profile::ExpandedSplit;
    const double expandedWidth = wasExpanded ? 976.0 : 1000.0;
    const double expandedHeight = wasExpanded ? 576.0 : 600.0;
    if (basis.width() >= expandedWidth && basis.height() >= expandedHeight
        && basis.width() - 320.0 - input.gap >= (wasExpanded ? 616.0 : 640.0))
        return Profile::ExpandedSplit;

    const bool wasMedium = input.hasPreviousProfile
        && (input.previousProfile == Profile::Medium || wasExpanded);
    const double shortSide = qMin(basis.width(), basis.height());
    if (shortSide >= (wasMedium ? 576.0 : 600.0))
        return Profile::Medium;

    const bool wasPortrait = input.hasPreviousProfile
        && input.previousProfile == Profile::CompactPortrait;
    const bool wasLandscape = input.hasPreviousProfile
        && input.previousProfile == Profile::CompactLandscape;
    const double orientationHysteresis = 24.0;
    const bool portrait = wasPortrait ? basis.height() >= basis.width() - orientationHysteresis
        : wasLandscape ? basis.height() > basis.width() + orientationHysteresis
        : basis.height() > basis.width();
    return portrait ? Profile::CompactPortrait : Profile::CompactLandscape;
}

QRectF bottomZone(const QRectF &rect, double fraction, double maximumHeight)
{
    const double desired = rect.height() * fraction;
    const double minimum = qMin(rect.height(), 2.0 * 48.0);
    const double height = qMin(rect.height(), qMax(minimum, qMin(maximumHeight, desired)));
    return QRectF(rect.left(), rect.bottom() - height, rect.width(), height);
}

bool placeRing(ResponsiveResult &result, int photoCount, const QSize &photoSize, double gap)
{
    if (photoCount == 0) {
        result.seatsRect = QRectF();
        result.photos.clear();
        return true;
    }
    const QRectF &area = result.seatsRect;
    const double rx = qMax(0.0, area.width() / 2.0 - photoSize.width() / 2.0);
    const double ry = qMax(0.0, area.height() / 2.0 - photoSize.height() / 2.0);
    double centerLeft = area.left();
    double centerRight = area.right();
    double centerTop = area.top();
    double centerBottom = area.bottom();
    result.photos.reserve(photoCount);
    for (int i = 0; i < photoCount; ++i) {
        const double angle = 0.7853981633974483
            - (6.2831853071795865 * i / qMax(1, photoCount));
        ResponsivePhotoPlacement placement;
        placement.seat = i;
        placement.center = QPointF(area.center().x() + rx * std::cos(angle),
                                   area.center().y() + ry * std::sin(angle));
        const QRectF photoRect(placement.center.x() - photoSize.width() / 2.0,
                               placement.center.y() - photoSize.height() / 2.0,
                               photoSize.width(), photoSize.height());
        if (!area.contains(photoRect))
            return false;
        if (placement.center.x() >= area.center().x())
            centerRight = qMin(centerRight, photoRect.left() - gap);
        else
            centerLeft = qMax(centerLeft, photoRect.right() + gap);
        if (placement.center.y() >= area.center().y())
            centerBottom = qMin(centerBottom, photoRect.top() - gap);
        else
            centerTop = qMax(centerTop, photoRect.bottom() + gap);
        for (int previous = 0; previous < result.photos.size(); ++previous) {
            const QPointF &otherCenter = result.photos[previous].center;
            const double dx = std::abs(placement.center.x() - otherCenter.x());
            const double dy = std::abs(placement.center.y() - otherCenter.y());
            const bool separated = dx >= photoSize.width() + gap
                || dy >= photoSize.height() + gap;
            if (!separated)
                return false;
        }
        result.photos.append(placement);
    }
    // Reserve the center for the pile/table content, clear of every seat photograph.
    const QRectF center(centerLeft, centerTop, centerRight - centerLeft,
                        centerBottom - centerTop);
    if (!validRect(center))
        return false;
    result.tableRect = center;
    return true;
}

bool placeRibbon(ResponsiveResult &result, int photoCount, const QSize &photoSize,
                 double gap, const QRectF &area, int firstVisibleSeat)
{
    result.seatPresentation = SeatPresentation::Ribbon;
    const double height = photoSize.height() + gap;
    if (area.width() <= 0.0 || area.height() < height) {
        result.seatsRect = QRectF();
        result.photos.clear();
        return true;
    }
    result.seatsRect = QRectF(area.left(), area.top(), area.width(), height);
    result.tableRect.setTop(qMin(result.tableRect.bottom(), result.seatsRect.bottom() + gap));
    result.photos.reserve(photoCount);
    result.visibleSeatCount = qMin(photoCount, qMax(1, int((area.width() + gap) / (photoSize.width() + gap))));
    result.firstVisibleSeat = qBound(0, firstVisibleSeat, qMax(0, photoCount - result.visibleSeatCount));
    const double usedWidth = result.visibleSeatCount * (photoSize.width() + gap) - gap;
    for (int i = 0; i < photoCount; ++i) {
        ResponsivePhotoPlacement placement;
        placement.seat = i;
        const int slot = i - result.firstVisibleSeat;
        placement.visible = slot >= 0 && slot < result.visibleSeatCount;
        placement.center = QPointF(result.seatsRect.center().x() - usedWidth / 2.0 + photoSize.width() / 2.0
                                       + slot * (photoSize.width() + gap),
                                   result.seatsRect.top() + photoSize.height() / 2.0);
        result.photos.append(placement);
    }
    return true;
}

// Portrait U: the canonical seat-ring order runs up the right column, right to
// left across the top row and down the left column; the table keeps the middle.
bool placeHorseshoe(ResponsiveResult &result, int photoCount, const QSize &photoSize, double gap)
{
    if (photoCount < 1 || photoCount > 19)
        return false;
    // The skin's kingdom bar overhangs the photo box; keep side seats off the screen edge.
    const QRectF area = result.seatsRect.adjusted(gap, 0.0, -gap, 0.0);
    const double w = photoSize.width();
    const double h = photoSize.height();
    int side = 0;
    for (int i = 0; i < photoCount; ++i) {
        const int region = SeatRingTable::regularSeatRegions[photoCount - 1][i];
        if (region == 3 || region == 5)
            ++side;
    }
    const int top = photoCount - 2 * side;
    const double columns = side > 0 ? w + gap : 0.0;
    QRectF span(area.left() + columns, area.top(), area.width() - 2.0 * columns, h);
    if (top * (w + gap) - gap > span.width())
        span = QRectF(area.left(), area.top(), area.width(), h);
    if (top * (w + gap) - gap > span.width())
        return false;
    const double sideTop = top > 0 ? area.top() + h + gap : area.top();
    if (side * (h + gap) - gap > area.bottom() - sideTop)
        return false;
    const QRectF table(area.left() + columns, sideTop, area.width() - 2.0 * columns, area.bottom() - sideTop);
    if (table.width() < w || table.height() < h)
        return false;

    result.photos.resize(photoCount);
    for (int i = 0; i < photoCount; ++i) {
        ResponsivePhotoPlacement &placement = result.photos[i];
        placement.seat = i;
        if (i < side) {
            const double step = (area.bottom() - sideTop) / side;
            placement.center = QPointF(area.right() - w / 2.0, area.bottom() - step * (i + 0.5));
        } else if (i < side + top) {
            const double step = span.width() / top;
            placement.center = QPointF(span.right() - step * (i - side + 0.5), area.top() + h / 2.0);
        } else {
            const double step = (area.bottom() - sideTop) / side;
            placement.center = QPointF(area.left() + w / 2.0, sideTop + step * (i - side - top + 0.5));
        }
    }
    result.tableRect = table;
    return true;
}
}

bool selectsTenFoot(const ResponsiveInput &input)
{
    // Single source of truth for the TV gate, fold precedence included so
    // fold devices never inherit TV-scoped sizing. Large rooms return from
    // computeResponsive before chooseProfile is reached; the predicate must
    // mirror that or large-room inputs would inherit TV sizing.
    return input.bigPicture && !input.largeRoom && !foldUsable(input)
        && input.stableRect.width() >= input.stableRect.height()
        && input.stableRect.width() >= 1280.0 && input.stableRect.height() >= 720.0;
}

double tenFootViewScale(const QSizeF &viewport)
{
    return qMax(1.0, qMin(viewport.width() / 1280.0, viewport.height() / 720.0));
}

TenFootSeat chooseTenFootSeat(int photoCount, double width, double gap,
                              const QSize &smallSize, const QSize &normalSize)
{
    // One gap stays free at each end: the kingdom bar overhangs the photo box
    // and TVs may overscan. The view zoom already provides the TV scale, so the
    // Normal layout is the ceiling; a taller ribbon would squeeze the table pile.
    const int seatWidth = qFloor((width - gap) / qMax(1, photoCount) - gap + 1e-6);
    TenFootSeat seat;
    seat.baseSize = seatWidth >= normalSize.width() ? normalSize : smallSize;
    seat.placedSize = seat.baseSize;
    seat.allVisible = seatWidth >= smallSize.width();
    if (seat.allVisible && seatWidth < normalSize.width()) {
        seat.scale = qreal(seatWidth) / smallSize.width();
        seat.placedSize = QSize(seatWidth, qRound(smallSize.height() * seat.scale));
    }
    return seat;
}

ResponsiveResult computeLargeRoom(const ResponsiveInput &input, const Result &frame)
{
    ResponsiveResult result;
    if (!frame.valid || input.photoCount < 20 || input.photoCount > 49
        || input.smallPhotoSize.isEmpty())
        return result;
    result.profile = Profile::LargeRoom;
    result.nativeChrome = result.logAlwaysVisible = true;
    result.mainRect = frame.sceneRect;
    result.logRect = frame.logRect;
    result.interactionRect = result.safeInteractionRect = frame.dashboardRect;
    // Only the opponent area changes: the skin still owns the entire right column.
    const QRectF area(frame.displayRect.left(), frame.displayRect.top(),
        frame.infoRect.left() - frame.displayRect.left() - input.gap,
        frame.dashboardRect.top() - frame.displayRect.top() - input.gap - qMax(0.0, input.promptHeight));
    result.headerRect = QRectF(area.topLeft(), QSizeF(area.width(), 48.0));
    const double gap = qMin(8.0, input.gap);
    const double miniHeight = qBound(44.0, (area.height() - 48.0 - 32.0 - 140.0 - 3 * gap) / 2.0, 144.0);
    result.seatsRect = QRectF(area.left(), result.headerRect.bottom(), area.width(), miniHeight);
    result.actionsRect = QRectF(area.left(), area.bottom() - miniHeight - 32.0, area.width(), miniHeight + 32.0);
    const QRectF content(area.left(), result.seatsRect.bottom() + gap, area.width(),
        qMax(1.0, result.actionsRect.top() - result.seatsRect.bottom() - 2 * gap));
    result.resolutionRect = QRectF(content.topLeft(), QSizeF(qMin(500.0, content.width() * 0.62), content.height()));
    result.tableRect = content;
    result.tableRect.setLeft(result.resolutionRect.right() + input.gap);
    // Canonical Photos stay in the scene as input owners, never as overview tiles.
    for (int i = 0; i < input.photoCount; ++i) {
        ResponsivePhotoPlacement place;
        place.seat = i; place.center = result.tableRect.center(); place.visible = false;
        result.photos.append(place);
    }
    result.tableCenter = result.tableRect.center();
    result.valid = validRect(result.tableRect) && result.photos.size() == input.photoCount;
    return result;
}

DashboardGeometry computeDashboard(const QSizeF &available, double handHeight,
    const QSizeF &equipment, const QSizeF &avatar,
    Handedness handedness, double skillHeight, double cardLift)
{
    DashboardGeometry result;
    const double gap = 8.0;
    const double heroWidth = qMin(avatar.width(), qMin(210.0, available.width() * 0.32));
    result.footerScale = heroWidth / qMax(1.0, avatar.width());
    // Reserve the full raised second row, not just the resting card rectangle.
    const double skillBottom = 48.0 + gap + qMax(48.0, skillHeight);
    result.height = qMax(skillBottom + gap + cardLift + handHeight + 4.0,
        48.0 + gap + avatar.height() * result.footerScale);
    const double height = available.height() > 0.0 ? available.height() : result.height;
    const double heroHeight = avatar.height() * result.footerScale;
    result.avatarPosition = QPointF(available.width() - heroWidth, qMax(0.0, height - heroHeight));
    // Equipment shares the hero footprint, like Photo, instead of adding a third column.
    result.equipmentScale = qMin(heroWidth / qMax(1.0, equipment.width()),
        heroHeight * 0.75 / qMax(1.0, equipment.height()));
    result.equipmentPosition = QPointF(result.avatarPosition.x() + (heroWidth - equipment.width() * result.equipmentScale) / 2,
        height - equipment.height() * result.equipmentScale);
    result.handRect = QRectF(0, 0, qMax(1.0, available.width() - heroWidth - gap), height);
    result.skillRect = QRectF(0, 48.0 + gap, result.handRect.width(),
        skillBottom - 48.0 - gap);
    result.handRowRect = QRectF(gap, height - handHeight - 4.0,
        qMax(1.0, result.handRect.width() - 2.0 * gap), handHeight);
    const double primaryWidth = qMax(1.0, (result.handRect.width() - gap) / 2.0);
    const QRectF leftAction(0, 0, primaryWidth, 48);
    const QRectF rightAction(primaryWidth + gap, 0, primaryWidth, 48);
    result.confirmRect = handedness == Handedness::Right ? rightAction : leftAction;
    result.cancelRect = handedness == Handedness::Right ? leftAction : rightAction;
    const double auxiliaryWidth = qMax(1.0, (heroWidth - 4.0) / 2.0);
    result.finishRect = QRectF(result.avatarPosition.x(), 0, auxiliaryWidth, 48);
    result.trustRect = QRectF(result.avatarPosition.x() + auxiliaryWidth + 4.0, 0, auxiliaryWidth, 48);
    return result;
}

ResponsiveResult computeResponsive(const ResponsiveInput &input)
{
    ResponsiveResult result;
    if (!validRect(input.stableRect) || !validRect(input.availableRect)
        || input.photoCount < 0 || input.photoCount > (input.largeRoom ? 49 : 19)
        || input.smallPhotoSize.width() <= 0 || input.smallPhotoSize.height() <= 0
        || !qIsFinite(input.gap) || input.gap < 0.0
        || !qIsFinite(input.minimumTouchTarget) || input.minimumTouchTarget <= 0.0
        || !qIsFinite(input.headerHeight) || input.headerHeight < 0.0
        || !qIsFinite(input.interactionHeightFraction) || input.interactionHeightFraction <= 0.0
        || !qIsFinite(input.minimumInteractionHeight) || input.minimumInteractionHeight < 0.0)
        return result;

    if (input.largeRoom && input.photoCount >= 20) {
        const QRectF area = input.availableRect;
        const double controls = qMin(area.height() * 0.42, qMax(180.0, input.minimumInteractionHeight));
        Result frame;
        frame.valid = true;
        frame.sceneRect = frame.displayRect = area;
        frame.dashboardRect = QRectF(area.left(), area.bottom() - controls, area.width(), controls);
        frame.infoRect = QRectF(area.right(), area.top(), 0, 0);
        result = computeLargeRoom(input, frame);
        result.nativeChrome = result.logAlwaysVisible = false;
        // Portrait uses the same overview and candidate semantics; the original
        // log remains an on-demand overlay, independent of roster browsing.
        if (input.logVisible) result.logRect = result.resolutionRect;
        return result;
    }

    // Accept platform fold snapshots only when they describe a real, contained hinge/crease.
    // A separating zero-width/height crease is valid; orientation comes from posture.
    bool foldValid = false;
    bool hasBoundedFoldFallback = false;
    QRectF firstPane;
    QRectF secondPane;
    QRectF foldFallbackPane;
    const bool hasFoldSignal = input.fold.separating
        || (input.fold.occluding && input.fold.bounds.width() > 0.0
            && input.fold.bounds.height() > 0.0);
    if (hasFoldSignal && input.fold.posture != FoldPosture::None
        && input.fold.bounds.width() >= 0.0 && input.fold.bounds.height() >= 0.0
        && containsBounds(input.stableRect, input.fold.bounds)) {
        const QRectF hinge = input.fold.bounds;
        if (input.fold.posture == FoldPosture::Book) {
            firstPane = QRectF(input.stableRect.left(), input.stableRect.top(),
                               hinge.left() - input.stableRect.left(), input.stableRect.height());
            secondPane = QRectF(hinge.right(), input.stableRect.top(),
                                input.stableRect.right() - hinge.right(), input.stableRect.height());
            foldValid = firstPane.width() >= 320.0 && secondPane.width() >= 320.0;
            if (!foldValid) {
                foldFallbackPane = firstPane.width() >= secondPane.width() ? firstPane : secondPane;
                hasBoundedFoldFallback = true;
            }
        } else if (input.fold.posture == FoldPosture::Tabletop) {
            firstPane = QRectF(input.stableRect.left(), input.stableRect.top(),
                               input.stableRect.width(), hinge.top() - input.stableRect.top());
            secondPane = QRectF(input.stableRect.left(), hinge.bottom(),
                                input.stableRect.width(), input.stableRect.bottom() - hinge.bottom());
            foldValid = firstPane.height() >= 240.0 && secondPane.height() >= 240.0;
            if (!foldValid) {
                foldFallbackPane = firstPane.height() >= secondPane.height() ? firstPane : secondPane;
                hasBoundedFoldFallback = true;
            }
        }
    }

    result.profile = chooseProfile(input, foldValid);
    result.valid = true;
    result.viewScale = input.viewScale;
    const double gap = input.gap;
    // Ten-foot confirm/cancel must stay hittable from a couch, not a desk.
    const double touch = result.profile == Profile::TenFoot
        ? qMax(64.0, input.minimumTouchTarget) : qMax(48.0, input.minimumTouchTarget);
    QRectF available = input.availableRect;
    if (hasBoundedFoldFallback)
        available = available.intersected(foldFallbackPane);

    if (result.profile == Profile::ExpandedSplit) {
        const double inspectorWidth = qMax(320.0, input.inspectorMinimumSize.width());
        const double inspectorGap = gap;
        const bool canSplit = available.width() - inspectorWidth - inspectorGap >= 640.0;
        if (canSplit) {
            result.inspectorRect = QRectF(available.right() - inspectorWidth, available.top(),
                                          inspectorWidth, available.height());
            result.mainRect = QRectF(available.left(), available.top(),
                                    available.width() - inspectorWidth - inspectorGap,
                                    available.height());
        } else {
            result.mainRect = available;
            if (input.inspectorRequested || input.inspectorPinned)
                result.inspectorRect = QRectF(available.right() - qMin(inspectorWidth, available.width()),
                                              available.top(), qMin(inspectorWidth, available.width()),
                                              available.height());
        }
    } else if (result.profile == Profile::Book) {
        result.mainRect = available.intersected(QRectF(firstPane.left(), available.top(),
                                                        firstPane.width(), available.height()));
        result.inspectorRect = available.intersected(QRectF(secondPane.left(), available.top(),
                                                             secondPane.width(), available.height()));
    } else if (result.profile == Profile::Tabletop) {
        result.mainRect = available.intersected(QRectF(available.left(), firstPane.top(),
                                                        available.width(), firstPane.height()));
        result.interactionRect = available.intersected(QRectF(available.left(), secondPane.top(),
                                                               available.width(), secondPane.height()));
    } else {
        result.mainRect = available;
        if (input.inspectorRequested || input.inspectorPinned) {
            const double drawerWidth = qMin(qMax(320.0, input.inspectorMinimumSize.width()),
                                            available.width());
            result.inspectorRect = QRectF(available.right() - drawerWidth, available.top(),
                                          drawerWidth, available.height());
        }
    }
    const bool usesTabletopInteractionPane = result.profile == Profile::Tabletop
        && !result.interactionRect.isEmpty();
    if (!validRect(result.mainRect)) {
        result.valid = false;
        return result;
    }

    // Reserve the launcher inside the selected unoccluded pane. A view must not
    // guess this offset before fold fallback chooses a different pane.
    if (input.headerHeight > 0.0
        && result.mainRect.height() >= input.headerHeight + 2.0 * touch) {
        result.headerRect = QRectF(result.mainRect.left(), result.mainRect.top(),
                                   result.mainRect.width(), input.headerHeight);
        result.mainRect.setTop(result.headerRect.bottom());
    }
    result.tableRect = result.mainRect;
    if (result.interactionRect.isEmpty()) {
        result.interactionRect = bottomZone(result.mainRect, input.interactionHeightFraction, 400.0);
        if (input.minimumInteractionHeight > 0.0) {
            const double height = qMin(result.mainRect.height() * 0.65,
                qMax(result.interactionRect.height(), input.minimumInteractionHeight));
            result.interactionRect.setTop(result.mainRect.bottom() - height);
        }
    } else if (result.profile == Profile::Tabletop)
        result.interactionRect = inset(result.interactionRect, qMin(gap, result.interactionRect.height() / 4.0));

    if (!usesTabletopInteractionPane)
        result.tableRect.setBottom(qMax(result.tableRect.top(), result.interactionRect.top() - gap));

    // A visible log panel occupies only the table band above interaction controls.
    if (input.logVisible && input.stableRect.height() > input.stableRect.width()
        && validRect(result.tableRect)) {
        // The native log opens over the table, leaving seats and the hand in place.
        result.logRect = result.tableRect;
    } else if (input.logVisible && result.profile != Profile::TenFoot && validRect(result.tableRect)) {
        const double panelWidth = qMin(result.tableRect.width() * 0.28, 320.0);
        const double panelHeight = result.tableRect.height();
        const QRectF panelColumn(result.tableRect.right() - panelWidth, result.tableRect.top(),
                                 panelWidth, panelHeight);
        result.tableRect.setRight(panelColumn.left() - gap);
        result.logRect = panelColumn;
    }

    const double actionHeight = qMin(touch, result.interactionRect.height());
    result.actionsRect = QRectF(result.interactionRect.left(),
                                result.interactionRect.bottom() - actionHeight,
                                result.interactionRect.width(), actionHeight);
    const double contentHeight = qMax(0.0, result.actionsRect.top() - result.interactionRect.top());
    const double handHeight = qMin(120.0, contentHeight * 0.6);
    result.handRect = QRectF(result.interactionRect.left(), result.interactionRect.top(),
                             result.interactionRect.width(), handHeight);
    result.promptRect = QRectF(result.handRect.left(), result.handRect.bottom(),
                               result.handRect.width(),
                               qMax(0.0, result.actionsRect.top() - result.handRect.bottom()));
    result.safeInteractionRect = inset(result.interactionRect,
                                       qMin(gap, qMin(result.interactionRect.width(), result.interactionRect.height()) / 4.0));
    result.seatsRect = result.tableRect;
    result.seatPresentation = SeatPresentation::Ring;
    const QRectF seatArea = result.tableRect;
    const bool portraitSeats = input.stableRect.height() > input.stableRect.width();
    bool placed = false;
    if (result.profile == Profile::TenFoot) {
        // The TV profile keeps every seat in one readable top row; the ribbon's
        // paging (firstVisibleSeat) preserves access to overflow opponents.
        placed = placeRibbon(result, input.photoCount, input.smallPhotoSize, gap,
                             seatArea, input.firstVisibleSeat);
    } else if (portraitSeats && input.photoCount > 0) {
        placed = placeHorseshoe(result, input.photoCount, input.smallPhotoSize, gap);
    } else {
        placed = placeRing(result, input.photoCount, input.smallPhotoSize, gap);
    }
    if (!placed) {
        result.photos.clear();
        result.tableRect = seatArea;
        if (!placeRibbon(result, input.photoCount, input.smallPhotoSize, gap, seatArea, input.firstVisibleSeat)) {
            result.valid = false;
            return result;
        }
    }
    if (result.profile == Profile::TenFoot && validRect(result.tableRect)) {
        // The TV room keeps the desktop's battle log as a right-hand column of the
        // table band, under the seat ribbon so the seats keep the full width. The
        // game timer heads that column, and a strip at the top of the remaining
        // table hosts the controller button legend, so neither covers the table.
        const double timerHeight = 32.0;
        const double hintHeight = 32.0;
        const QRectF band = result.tableRect;
        const double panelWidth = qMin(band.width() * 0.28, 320.0);
        if (band.width() - panelWidth - gap >= 640.0 && band.height() >= timerHeight + 4.0 * hintHeight) {
            result.timerRect = QRectF(band.right() - panelWidth, band.top(), panelWidth, timerHeight);
            result.logRect = QRectF(band.right() - panelWidth, result.timerRect.bottom(),
                                    panelWidth, band.bottom() - result.timerRect.bottom());
            result.logAlwaysVisible = true;
            result.tableRect.setRight(result.logRect.left() - gap);
        }
        if (result.tableRect.height() >= 4.0 * hintHeight) {
            result.hintRect = QRectF(result.tableRect.left(), result.tableRect.top(),
                                     result.tableRect.width(), hintHeight);
            result.tableRect.setTop(result.hintRect.bottom() + gap / 2.0);
        }
    }
    result.tableCenter = validRect(result.tableRect) ? result.tableRect.center() : result.mainRect.center();

    // Handedness moves only the primary action target; hand and seat order stay stable.
    if (input.handedness != Handedness::None) {
        const double targetWidth = qMax(0.0, result.interactionRect.width() / 2.0 - gap / 2.0);
        result.safeInteractionRect.setWidth(targetWidth);
        if (input.handedness == Handedness::Left)
            result.safeInteractionRect.moveLeft(result.interactionRect.left() + gap);
        else
            result.safeInteractionRect.moveRight(result.interactionRect.right() - gap);
    }
    return result;
}
}
