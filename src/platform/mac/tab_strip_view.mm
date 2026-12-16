#import "platform/mac/tab_strip_view.h"

#import "platform/mac/browser_tab.h"
#import "platform/mac/menu_shortcuts.h"
#import "platform/mac/profile_colors.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include "core/tab_strip_layout.h"

namespace {

constexpr CGFloat kTabGap = 1;
constexpr CGFloat kMoreButtonWidth = 40;
constexpr CGFloat kNewTabButtonWidth = 26;
constexpr CGFloat kGroupGap = 8;
constexpr CGFloat kLabelGap = 4;
constexpr CGFloat kMaxLabelWidth = 160;
// Room for the SSH tunnel dot before a group's name (017).
constexpr CGFloat kTunnelDotSpace = 11;
constexpr CGFloat kGroupLineHeight = 2;
constexpr CGFloat kCloseButtonSize = 16;
constexpr CGFloat kIconSize = 16;
constexpr CGFloat kTabPadding = 8;
// The narrowest tab: icon and close button (003).
constexpr CGFloat kIconOnlyTabWidth =
    kTabPadding * 2 + kIconSize + kCloseButtonSize + 6;
// Horizontal mouse movement that turns a click into a drag.
constexpr CGFloat kDragThreshold = 4;
// How far above or below the strip a drag leaves it (026).
constexpr CGFloat kDetachDistance = 12;

NSColor* StripBackgroundColor() {
  return [NSColor.windowBackgroundColor
      blendedColorWithFraction:0.10
                       ofColor:NSColor.labelColor];
}

NSColor* ActiveTabColor() {
  return NSColor.windowBackgroundColor;
}

// What a view shows, as the image that follows the mouse when it is
// dragged out of the strip (026).
NSImage* SnapshotOf(NSView* view) {
  NSBitmapImageRep* rep =
      [view bitmapImageRepForCachingDisplayInRect:view.bounds];
  [view cacheDisplayInRect:view.bounds toBitmapImageRep:rep];
  NSImage* image = [[NSImage alloc] initWithSize:view.bounds.size];
  [image addRepresentation:rep];
  return image;
}

}  // namespace

@class BRTabView;
@class BRGroupLabelView;

@interface BRTabStripView ()
- (void)tabViewMouseDown:(BRTabView*)tabView event:(NSEvent*)event;
- (void)groupLabelClicked:(BRGroupLabelView*)label;
- (void)groupLabelMouseDown:(BRGroupLabelView*)label event:(NSEvent*)event;
- (nullable NSMenu*)menuForGroupLabel:(BRGroupLabelView*)label;
- (void)tabViewClose:(BRTabView*)tabView;
- (void)tabViewToggleMute:(BRTabView*)tabView;
- (nullable NSMenu*)menuForTabView:(BRTabView*)tabView;
@end

// One tab: icon (or spinner), title, and a close button behind a divider so a
// drag never starts on the close button by accident (003).
@interface BRTabView : NSView
@property(nonatomic) brouk::TabId tabId;
@property(nonatomic) BOOL active;
// Pinned tabs carry a pin badge on their icon.
@property(nonatomic) BOOL pinned;
@property(nonatomic, weak) BRTabStripView* strip;
- (void)updateFromTab:(BRTab*)tab;
@end

@implementation BRTabView {
  NSImageView* _icon;
  NSProgressIndicator* _spinner;
  NSTextField* _label;
  NSButton* _close;
  NSButton* _audio;  // Speaker: shown while playing or muted; click mutes.
  NSImageView* _pin;
  NSString* _title;
  BOOL _paused;  // Task manager (020): a pause icon and a dimmed title.
  BOOL _hovered;
  NSTrackingArea* _tracking;
}

- (instancetype)initWithFrame:(NSRect)frame {
  if ((self = [super initWithFrame:frame])) {
    _icon = [[NSImageView alloc] initWithFrame:NSZeroRect];
    _icon.imageScaling = NSImageScaleProportionallyUpOrDown;
    [self addSubview:_icon];

    _spinner = [[NSProgressIndicator alloc] initWithFrame:NSZeroRect];
    _spinner.style = NSProgressIndicatorStyleSpinning;
    _spinner.controlSize = NSControlSizeSmall;
    _spinner.displayedWhenStopped = NO;
    [self addSubview:_spinner];

    _label = [NSTextField labelWithString:@""];
    _label.lineBreakMode = NSLineBreakByTruncatingTail;
    _label.font = [NSFont systemFontOfSize:12];
    _label.cell.usesSingleLineMode = YES;
    [self addSubview:_label];

    _close = [NSButton
        buttonWithImage:[NSImage imageWithSystemSymbolName:@"xmark"
                                  accessibilityDescription:@"Close tab"]
                 target:self
                 action:@selector(closeClicked:)];
    _close.bordered = NO;
    _close.imagePosition = NSImageOnly;
    _close.symbolConfiguration = [NSImageSymbolConfiguration
        configurationWithPointSize:9
                            weight:NSFontWeightSemibold];
    _close.contentTintColor = NSColor.secondaryLabelColor;
    [self addSubview:_close];

    _audio = [NSButton buttonWithImage:[NSImage new]
                                target:self
                                action:@selector(audioClicked:)];
    _audio.bordered = NO;
    _audio.imagePosition = NSImageOnly;
    _audio.symbolConfiguration = [NSImageSymbolConfiguration
        configurationWithPointSize:10
                            weight:NSFontWeightMedium];
    _audio.contentTintColor = NSColor.secondaryLabelColor;
    _audio.hidden = YES;
    [self addSubview:_audio];

    _pin = [NSImageView
        imageViewWithImage:[NSImage imageWithSystemSymbolName:@"pin.fill"
                                     accessibilityDescription:nil]];
    _pin.symbolConfiguration = [NSImageSymbolConfiguration
        configurationWithPointSize:8
                            weight:NSFontWeightBold];
    _pin.contentTintColor = NSColor.controlAccentColor;
    _pin.hidden = YES;
    [self addSubview:_pin];

    self.accessibilityElement = YES;
    self.accessibilityRole = NSAccessibilityRadioButtonRole;
  }
  return self;
}

- (void)setPinned:(BOOL)pinned {
  if (_pinned != pinned) {
    _pinned = pinned;
    _pin.hidden = !pinned;
    [self updateDescriptions];
    self.needsDisplay = YES;
  }
}

- (void)updateDescriptions {
  NSString* title = _title ?: @"";
  NSString* tip =
      _paused ? [NSString stringWithFormat:@"%@ (paused)", title] : title;
  self.toolTip =
      _pinned ? [NSString stringWithFormat:@"%@ (pinned)", tip] : tip;
  NSString* label =
      _paused ? [NSString stringWithFormat:@"Paused, %@", title] : title;
  self.accessibilityLabel =
      _pinned ? [NSString stringWithFormat:@"Pinned, %@", label] : label;
}

- (void)updateLabelColor {
  _label.textColor = _paused   ? NSColor.tertiaryLabelColor
                     : _active ? NSColor.labelColor
                               : NSColor.secondaryLabelColor;
}

- (BOOL)isFlipped {
  return YES;
}

- (BOOL)mouseDownCanMoveWindow {
  return NO;
}

- (void)updateTrackingAreas {
  [super updateTrackingAreas];
  if (_tracking) {
    [self removeTrackingArea:_tracking];
  }
  _tracking = [[NSTrackingArea alloc]
      initWithRect:NSZeroRect
           options:NSTrackingMouseEnteredAndExited |
                   NSTrackingActiveInActiveApp | NSTrackingInVisibleRect
             owner:self
          userInfo:nil];
  [self addTrackingArea:_tracking];
}

- (void)mouseEntered:(NSEvent*)event {
  _hovered = YES;
  self.needsDisplay = YES;
}

- (void)mouseExited:(NSEvent*)event {
  _hovered = NO;
  self.needsDisplay = YES;
}

- (void)setActive:(BOOL)active {
  _active = active;
  self.accessibilityValue = @(active);
  [self updateLabelColor];
  self.needsDisplay = YES;
}

- (void)updateFromTab:(BRTab*)tab {
  NSString* title = tab.title.length ? tab.title : tab.url;
  if (title.length == 0 || [title isEqualToString:@"about:blank"]) {
    title = @"New Tab";
  }
  _label.stringValue = title;
  _title = title;
  _paused = tab.isPaused;
  [self updateDescriptions];
  [self updateLabelColor];
  _close.toolTip = brouk::mac::ToolTip(@"Close tab", "close_tab");
  if (_paused) {
    _icon.image = [NSImage imageWithSystemSymbolName:@"pause.circle.fill"
                            accessibilityDescription:@"Paused"];
    _icon.contentTintColor = NSColor.systemOrangeColor;
  } else {
    _icon.image = tab.favicon
                      ?: [NSImage imageWithSystemSymbolName:@"globe"
                                   accessibilityDescription:nil];
    _icon.contentTintColor = nil;
  }
  BOOL showAudio = tab.isAudible || tab.isMuted;
  if (showAudio) {
    BOOL muted = tab.isMuted;
    _audio.image =
        [NSImage imageWithSystemSymbolName:muted ? @"speaker.slash.fill"
                                                 : @"speaker.wave.2.fill"
                  accessibilityDescription:muted ? @"Unmute tab" : @"Mute tab"];
    _audio.toolTip = muted ? @"Unmute tab" : @"Mute tab";
  }
  if (_audio.hidden == showAudio) {
    _audio.hidden = !showAudio;
    self.needsLayout = YES;
  }
  if (tab.isLoading) {
    _icon.hidden = YES;
    [_spinner startAnimation:nil];
  } else {
    [_spinner stopAnimation:nil];
    _icon.hidden = NO;
  }
}

- (void)layout {
  [super layout];
  NSRect b = self.bounds;
  CGFloat midY = NSMidY(b);
  CGFloat closeX = NSMaxX(b) - kTabPadding - kCloseButtonSize;
  _close.frame = NSMakeRect(closeX, midY - kCloseButtonSize / 2,
                            kCloseButtonSize, kCloseButtonSize);
  // Narrow tabs show only icon and close button.
  BOOL showIcon = b.size.width >= kIconOnlyTabWidth;
  NSRect iconRect =
      NSMakeRect(kTabPadding, midY - kIconSize / 2, kIconSize, kIconSize);
  _icon.frame = iconRect;
  _spinner.frame = iconRect;
  _icon.alphaValue = showIcon ? 1 : 0;
  // The pin sits on the icon's top-right corner, so it shows at any width.
  _pin.frame = NSMakeRect(NSMaxX(iconRect) - 5, NSMinY(iconRect) - 4, 10, 10);
  CGFloat labelX = NSMaxX(iconRect) + 6;
  CGFloat labelEnd = closeX - 6;
  if (!_audio.hidden) {
    _audio.frame = NSMakeRect(closeX - 8 - 16, midY - 8, 16, 16);
    labelEnd = NSMinX(_audio.frame) - 2;
  }
  CGFloat labelWidth = labelEnd - labelX;
  _label.hidden = labelWidth < 12;
  _label.frame =
      NSMakeRect(labelX, midY - 8, std::max<CGFloat>(labelWidth, 0), 16);
}

- (void)drawRect:(NSRect)dirtyRect {
  NSRect b = NSInsetRect(self.bounds, 0, 0);
  if (_active || _hovered || _pinned) {
    // Pinned tabs keep a faint background, so they stand out from the rest.
    NSColor* fill = _active ? ActiveTabColor()
                    : _hovered
                        ? [ActiveTabColor() colorWithAlphaComponent:0.5]
                        : [ActiveTabColor() colorWithAlphaComponent:0.25];
    NSRect r =
        NSMakeRect(b.origin.x, b.origin.y + 4, b.size.width, b.size.height - 4);
    NSBezierPath* path = [NSBezierPath bezierPathWithRoundedRect:r
                                                         xRadius:7
                                                         yRadius:7];
    [fill setFill];
    [path fill];
    // Square off the bottom so the active tab joins the toolbar.
    if (_active) {
      NSRectFill(NSMakeRect(r.origin.x, NSMaxY(r) - 8, r.size.width, 8));
    }
  }
  // Divider between the drag area and the close button.
  NSRect closeFrame = _close.frame;
  [[NSColor.separatorColor colorWithAlphaComponent:0.6] setFill];
  NSRectFill(NSMakeRect(NSMinX(closeFrame) - 4, NSMidY(b) - 6, 1, 12));
}

- (void)mouseDown:(NSEvent*)event {
  [_strip tabViewMouseDown:self event:event];
}

- (void)otherMouseUp:(NSEvent*)event {
  // Middle click closes the tab, as in Chrome.
  if (event.buttonNumber == 2) {
    [_strip tabViewClose:self];
  }
}

- (void)closeClicked:(id)sender {
  [_strip tabViewClose:self];
}

- (void)audioClicked:(id)sender {
  [_strip tabViewToggleMute:self];
}

- (nullable NSMenu*)menuForEvent:(NSEvent*)event {
  return [_strip menuForTabView:self];
}

- (BOOL)accessibilityPerformPress {
  [_strip.delegate tabStripDidSelectTab:_tabId];
  return YES;
}

// VoiceOver's "show menu" opens the right-click menu.
- (BOOL)accessibilityPerformShowMenu {
  NSMenu* menu = [_strip menuForTabView:self];
  [menu popUpMenuPositioningItem:nil
                      atLocation:NSMakePoint(0, NSMaxY(self.bounds))
                          inView:self];
  return menu != nil;
}

@end

@implementation BRTabGroupInfo

- (instancetype)init {
  if ((self = [super init])) {
    _tunnelState = BRTunnelStateNone;
  }
  return self;
}

@end

@implementation BRTabDropPlace
@end

@implementation BRWindowChoice
@end

// A group's label: a chip in the profile's colour with its name and number
// of tabs. Clicking it collapses or expands the group (003).
@interface BRGroupLabelView : NSView
@property(nonatomic, copy) NSString* profileId;
@property(nonatomic, weak) BRTabStripView* strip;
// Collapsed by the layout for lack of space (clicking switches to it).
@property(nonatomic) BOOL autoCollapsed;
- (void)updateWithGroup:(BRTabGroupInfo*)group;
- (CGFloat)preferredWidth;
@end

@implementation BRGroupLabelView {
  NSString* _colorName;
  NSString* _name;
  NSUInteger _count;
  NSString* _text;
  BOOL _collapsed;  // By the user.
  NSInteger _tunnelState;
  NSString* _tunnelText;
}

- (BOOL)isFlipped {
  return YES;
}

- (BOOL)mouseDownCanMoveWindow {
  return NO;
}

- (NSDictionary*)textAttributes {
  return @{
    NSFontAttributeName : [NSFont systemFontOfSize:11
                                            weight:NSFontWeightSemibold],
    NSForegroundColorAttributeName :
        brouk::mac::ProfileTextColor(_colorName.UTF8String ?: ""),
  };
}

- (void)updateWithGroup:(BRTabGroupInfo*)group {
  _colorName = group.colorName;
  _collapsed = group.collapsed;
  _name = group.name;
  _count = group.tabs.count;
  _tunnelState = group.tunnelState;
  _tunnelText = group.tunnelText;
  _text = _count > 0
              ? [NSString stringWithFormat:@"%@  %lu", _name,
                                           static_cast<unsigned long>(_count)]
              : _name;
  self.accessibilityElement = YES;
  self.accessibilityRole = NSAccessibilityButtonRole;
  [self updateDescriptions];
  self.needsDisplay = YES;
}

- (void)setAutoCollapsed:(BOOL)autoCollapsed {
  if (_autoCollapsed != autoCollapsed) {
    _autoCollapsed = autoCollapsed;
    [self updateDescriptions];
    self.needsDisplay = YES;
  }
}

- (BOOL)shownCollapsed {
  return _collapsed || _autoCollapsed;
}

- (void)updateDescriptions {
  NSString* tabs = _count == 1 ? @"tab" : @"tabs";
  unsigned long count = _count;
  NSString* action = _autoCollapsed ? @"show its tabs"
                     : _collapsed   ? @"expand"
                                    : @"collapse";
  NSString* tooltip = [NSString
      stringWithFormat:@"%@: %lu %@. Click to %@.", _name, count, tabs, action];
  NSString* label = [NSString
      stringWithFormat:@"Profile %@, %lu %@, %@", _name, count, tabs,
                       [self shownCollapsed] ? @"collapsed" : @"expanded"];
  if ([self hasTunnel] && _tunnelText.length > 0) {
    tooltip = [NSString stringWithFormat:@"%@\n%@", tooltip, _tunnelText];
    label = [NSString stringWithFormat:@"%@, %@", label, _tunnelText];
  }
  self.toolTip = tooltip;
  self.accessibilityLabel = label;
}

- (BOOL)hasTunnel {
  return _tunnelState != BRTunnelStateNone;
}

// The tunnel's state as a dot before the name: green connected, orange
// connecting, red failed, hollow disconnected (017).
- (void)drawTunnelDotIn:(NSRect)rect onColor:(BOOL)onColor {
  NSBezierPath* dot = [NSBezierPath bezierPathWithOvalInRect:rect];
  NSColor* color = nil;
  switch (_tunnelState) {
    case BRTunnelStateConnected:
      color = NSColor.systemGreenColor;
      break;
    case BRTunnelStateConnecting:
      color = NSColor.systemOrangeColor;
      break;
    case BRTunnelStateFailed:
      color = NSColor.systemRedColor;
      break;
    default:
      break;
  }
  NSColor* outline =
      onColor ? brouk::mac::ProfileTextColor(_colorName.UTF8String ?: "")
              : NSColor.labelColor;
  if (color) {
    [color setFill];
    [dot fill];
    [outline setStroke];
    dot.lineWidth = 1;
    [dot stroke];
  } else {
    [outline setStroke];
    dot.lineWidth = 1.2;
    [dot stroke];
  }
}

- (CGFloat)preferredWidth {
  CGFloat text = [_text sizeWithAttributes:[self textAttributes]].width;
  CGFloat dot = [self hasTunnel] ? kTunnelDotSpace : 0;
  return std::min(std::ceil(text) + 16 + dot, kMaxLabelWidth);
}

- (void)drawRect:(NSRect)dirtyRect {
  NSRect chip = NSInsetRect(self.bounds, 0, (self.bounds.size.height - 20) / 2);
  chip.origin.y += 2;
  NSColor* color = brouk::mac::ProfileColor(_colorName.UTF8String ?: "");
  NSBezierPath* path = [NSBezierPath bezierPathWithRoundedRect:chip
                                                       xRadius:6
                                                       yRadius:6];
  BOOL collapsed = [self shownCollapsed];
  if (collapsed) {
    // Collapsed: outlined, so it reads as "closed" at a glance.
    [color setStroke];
    path.lineWidth = 1.5;
    [[color colorWithAlphaComponent:0.15] setFill];
    [path fill];
    [path stroke];
  } else {
    [color setFill];
    [path fill];
  }
  NSMutableDictionary* attributes = [[self textAttributes] mutableCopy];
  if (collapsed) {
    attributes[NSForegroundColorAttributeName] = NSColor.labelColor;
  }
  NSMutableParagraphStyle* style = [[NSMutableParagraphStyle alloc] init];
  style.lineBreakMode = NSLineBreakByTruncatingTail;
  style.alignment = NSTextAlignmentCenter;
  attributes[NSParagraphStyleAttributeName] = style;
  NSRect textRect = NSInsetRect(chip, 6, 0);
  if ([self hasTunnel]) {
    NSRect dot = NSMakeRect(chip.origin.x + 7,
                            chip.origin.y + (chip.size.height - 7) / 2, 7, 7);
    [self drawTunnelDotIn:dot onColor:!collapsed];
    textRect.origin.x += kTunnelDotSpace;
    textRect.size.width -= kTunnelDotSpace;
  }
  textRect.origin.y += (chip.size.height - 14) / 2;
  textRect.size.height = 14;
  [_text drawInRect:textRect withAttributes:attributes];
}

- (void)mouseDown:(NSEvent*)event {
  [_strip groupLabelMouseDown:self event:event];
}

- (nullable NSMenu*)menuForEvent:(NSEvent*)event {
  return [_strip menuForGroupLabel:self];
}

- (BOOL)accessibilityPerformPress {
  [_strip groupLabelClicked:self];
  return YES;
}

- (BOOL)accessibilityPerformShowMenu {
  NSMenu* menu = [_strip menuForGroupLabel:self];
  [menu popUpMenuPositioningItem:nil
                      atLocation:NSMakePoint(0, NSMaxY(self.bounds))
                          inView:self];
  return menu != nil;
}

@end

// The coloured line under a group's tabs.
@interface BRGroupLineView : NSView
@property(nonatomic, copy) NSString* colorName;
@end

@implementation BRGroupLineView
- (void)drawRect:(NSRect)dirtyRect {
  [brouk::mac::ProfileColor(_colorName.UTF8String ?: "") setFill];
  NSRectFill(self.bounds);
}
@end

@implementation BRTabStripView {
  NSArray<BRTabGroupInfo*>* _groups;
  NSMutableArray<BRTabView*>* _tabViews;  // All visible tabs, left to right.
  NSMutableDictionary<NSString*, BRGroupLabelView*>* _labels;
  NSMutableDictionary<NSString*, NSButton*>* _plusButtons;
  NSMutableDictionary<NSString*, BRGroupLineView*>* _lines;
  // "N more" buttons of groups that hide some tabs.
  NSMutableDictionary<NSString*, NSButton*>* _moreButtons;
  NSMutableDictionary<NSNumber*, BRTab*>* _tabsById;
  brouk::TabId _activeTabId;
  // Dragging tabs (026): the insertion mark, and tabs being dragged out.
  NSView* _dropMark;
  std::vector<brouk::TabId> _fadedTabs;
}

- (instancetype)initWithFrame:(NSRect)frame {
  if ((self = [super initWithFrame:frame])) {
    _groups = @[];
    _tabViews = [NSMutableArray array];
    _labels = [NSMutableDictionary dictionary];
    _plusButtons = [NSMutableDictionary dictionary];
    _lines = [NSMutableDictionary dictionary];
    _moreButtons = [NSMutableDictionary dictionary];
    _tabsById = [NSMutableDictionary dictionary];
    self.accessibilityRole = NSAccessibilityTabGroupRole;
    self.accessibilityLabel = @"Tabs";
  }
  return self;
}

- (BOOL)isFlipped {
  return YES;
}

// VoiceOver reads groups and tabs left to right, whatever order their
// views were added in.
- (nullable NSArray*)accessibilityChildren {
  return [[super accessibilityChildren]
      sortedArrayUsingComparator:^NSComparisonResult(id a, id b) {
        CGFloat ax = NSMinX([a accessibilityFrame]);
        CGFloat bx = NSMinX([b accessibilityFrame]);
        return ax < bx   ? NSOrderedAscending
               : ax > bx ? NSOrderedDescending
                         : NSOrderedSame;
      }];
}

// Fill only our bounds: since macOS 14 views do not clip to their bounds and
// dirtyRect may extend beyond them.
- (void)drawRect:(NSRect)dirtyRect {
  [StripBackgroundColor() setFill];
  NSRectFill(self.bounds);
}

- (void)mouseDown:(NSEvent*)event {
  // Empty strip area behaves like a title bar.
  if (event.clickCount == 2) {
    [self.window performZoom:nil];
  } else {
    [self.window performWindowDragWithEvent:event];
  }
}

- (BRTabView*)tabViewForTab:(BRTab*)tab {
  for (BRTabView* existing in _tabViews) {
    if (existing.tabId == tab.tabId) {
      return existing;
    }
  }
  BRTabView* view = [[BRTabView alloc] initWithFrame:NSZeroRect];
  view.tabId = tab.tabId;
  view.strip = self;
  [self addSubview:view];
  return view;
}

- (void)setGroups:(NSArray<BRTabGroupInfo*>*)groups
      activeTabId:(brouk::TabId)activeTabId {
  _groups = [groups copy];
  _activeTabId = activeTabId;
  [_tabsById removeAllObjects];
  // Reuse views so hover and animation state survive updates.
  NSMutableArray<BRTabView*>* views = [NSMutableArray array];
  NSMutableSet<NSString*>* profiles = [NSMutableSet set];
  for (BRTabGroupInfo* group in groups) {
    [profiles addObject:group.profileId];
    BRGroupLabelView* label = _labels[group.profileId];
    if (!label) {
      label = [[BRGroupLabelView alloc] initWithFrame:NSZeroRect];
      label.profileId = group.profileId;
      label.strip = self;
      [self addSubview:label];
      _labels[group.profileId] = label;
    }
    [label updateWithGroup:group];

    NSButton* plus = _plusButtons[group.profileId];
    if (!plus) {
      plus = [NSButton
          buttonWithImage:[NSImage imageWithSystemSymbolName:@"plus"
                                    accessibilityDescription:@"New tab"]
                   target:self
                   action:@selector(plusClicked:)];
      plus.bordered = NO;
      plus.identifier = group.profileId;
      [self addSubview:plus];
      _plusButtons[group.profileId] = plus;
    }
    plus.toolTip = [NSString stringWithFormat:@"New tab in %@", group.name];
    plus.accessibilityLabel = plus.toolTip;
    plus.contentTintColor =
        brouk::mac::ProfileColor(group.colorName.UTF8String ?: "");

    BRGroupLineView* line = _lines[group.profileId];
    if (!line) {
      line = [[BRGroupLineView alloc] initWithFrame:NSZeroRect];
      _lines[group.profileId] = line;
    }
    line.colorName = group.colorName;
    line.needsDisplay = YES;

    for (BRTab* tab in group.tabs) {
      _tabsById[@(tab.tabId)] = tab;
    }
    if (group.collapsed) {
      continue;
    }
    for (NSUInteger i = 0; i < group.tabs.count; ++i) {
      BRTab* tab = group.tabs[i];
      BRTabView* view = [self tabViewForTab:tab];
      view.active = tab.tabId == activeTabId;
      view.pinned = i < group.pinnedCount;
      [view updateFromTab:tab];
      [views addObject:view];
    }
  }
  for (BRTabView* old in _tabViews) {
    if (![views containsObject:old]) {
      [old removeFromSuperview];
    }
  }
  _tabViews = views;
  for (NSString* profile in [_labels.allKeys copy]) {
    if (![profiles containsObject:profile]) {
      [_labels[profile] removeFromSuperview];
      [_plusButtons[profile] removeFromSuperview];
      [_lines[profile] removeFromSuperview];
      [_moreButtons[profile] removeFromSuperview];
      [_labels removeObjectForKey:profile];
      [_plusButtons removeObjectForKey:profile];
      [_lines removeObjectForKey:profile];
      [_moreButtons removeObjectForKey:profile];
    }
  }
  self.needsLayout = YES;
}

- (void)updateTab:(BRTab*)tab {
  for (BRTabView* view in _tabViews) {
    if (view.tabId == tab.tabId) {
      [view updateFromTab:tab];
    }
  }
}

// Labels and "+" buttons keep their size; the tabs share the rest, as
// brouk::LayoutTabStrip decides.
- (std::vector<brouk::TabStripGroupLayout>)computeLayout {
  brouk::TabStripLayoutInput input;
  input.width = self.bounds.size.width - _leadingInset;
  input.metrics.tab_gap = kTabGap;
  input.metrics.min_tab_width = kIconOnlyTabWidth;
  input.metrics.more_button_width = kMoreButtonWidth;
  for (NSUInteger g = 0; g < _groups.count; ++g) {
    BRTabGroupInfo* group = _groups[g];
    input.groups.push_back(
        {.fixed_width = [_labels[group.profileId] preferredWidth] + kLabelGap +
                        kNewTabButtonWidth + kGroupGap,
         .tab_count = group.tabs.count,
         .pinned_count = group.pinnedCount,
         .collapsed = static_cast<bool>(group.collapsed)});
    for (NSUInteger t = 0; t < group.tabs.count; ++t) {
      if (group.tabs[t].tabId == _activeTabId) {
        input.active_group = g;
        input.active_tab = t;
      }
    }
  }
  return brouk::LayoutTabStrip(input);
}

- (NSButton*)moreButtonForGroup:(BRTabGroupInfo*)group {
  NSButton* more = _moreButtons[group.profileId];
  if (!more) {
    more = [NSButton buttonWithTitle:@""
                              target:self
                              action:@selector(moreClicked:)];
    more.bordered = NO;
    more.font = [NSFont systemFontOfSize:11 weight:NSFontWeightSemibold];
    more.contentTintColor = NSColor.secondaryLabelColor;
    more.identifier = group.profileId;
    [self addSubview:more];
    _moreButtons[group.profileId] = more;
  }
  return more;
}

- (void)layout {
  [super layout];
  std::vector<brouk::TabStripGroupLayout> layouts = [self computeLayout];
  CGFloat height = self.bounds.size.height;
  CGFloat x = _leadingInset;
  NSUInteger next = 0;
  for (NSUInteger g = 0; g < _groups.count; ++g) {
    BRTabGroupInfo* group = _groups[g];
    const brouk::TabStripGroupLayout& layout = layouts[g];
    BRGroupLabelView* label = _labels[group.profileId];
    label.autoCollapsed = layout.auto_collapsed;
    CGFloat labelWidth = [label preferredWidth];
    label.frame = NSMakeRect(x, 0, labelWidth, height);
    CGFloat groupStart = x;
    x += labelWidth + kLabelGap;
    if (!group.collapsed) {
      // Views exist for all tabs of groups the user did not collapse.
      for (NSUInteger t = 0; t < group.tabs.count; ++t) {
        BRTabView* view = _tabViews[next++];
        view.alphaValue =
            std::ranges::find(_fadedTabs, view.tabId) != _fadedTabs.end() ? 0.35
                                                                          : 1;
        CGFloat width = layout.tab_widths[t];
        view.hidden = width <= 0;
        if (width > 0) {
          view.frame = NSMakeRect(x, 0, width, height);
          x += width + kTabGap;
        }
      }
    }
    NSButton* more = _moreButtons[group.profileId];
    if (layout.hidden_count > 0) {
      more = [self moreButtonForGroup:group];
      unsigned long hidden = layout.hidden_count;
      more.title = [NSString stringWithFormat:@"+%lu", hidden];
      more.toolTip = [NSString stringWithFormat:@"%lu more %@", hidden,
                                                hidden == 1 ? @"tab" : @"tabs"];
      more.accessibilityLabel = more.toolTip;
      more.hidden = NO;
      more.frame =
          NSMakeRect(x, (height - 24) / 2 + 2, kMoreButtonWidth - 4, 24);
      x += kMoreButtonWidth;
    } else {
      more.hidden = YES;
    }
    _plusButtons[group.profileId].frame =
        NSMakeRect(x, (height - 24) / 2 + 2, kNewTabButtonWidth - 4, 24);
    x += kNewTabButtonWidth;
    // The group's line runs under its label, tabs and "+".
    BRGroupLineView* line = _lines[group.profileId];
    line.frame = NSMakeRect(groupStart, height - kGroupLineHeight,
                            x - groupStart - 4, kGroupLineHeight);
    if (line.superview != self) {
      [self addSubview:line positioned:NSWindowAbove relativeTo:nil];
    }
    x += kGroupGap;
  }
}

#pragma mark - Tab interaction

- (void)tabViewClose:(BRTabView*)tabView {
  [_delegate tabStripDidCloseTab:tabView.tabId];
}

- (void)tabViewToggleMute:(BRTabView*)tabView {
  [_delegate tabStripDidToggleMute:tabView.tabId];
}

- (void)groupLabelClicked:(BRGroupLabelView*)label {
  if (label.autoCollapsed) {
    [_delegate tabStripDidActivateGroup:label.profileId];
  } else {
    [_delegate tabStripDidToggleGroup:label.profileId];
  }
}

- (void)plusClicked:(NSButton*)sender {
  [_delegate tabStripDidRequestNewTabInProfile:sender.identifier];
}

// Lists the group's hidden tabs; choosing one switches to it.
- (void)moreClicked:(NSButton*)sender {
  NSMenu* menu = [[NSMenu alloc] initWithTitle:@""];
  for (BRTabGroupInfo* group in _groups) {
    if (![group.profileId isEqualToString:sender.identifier]) {
      continue;
    }
    for (BRTab* tab in group.tabs) {
      BRTabView* view = [self viewOfTab:tab.tabId];
      if (view && !view.hidden) {
        continue;
      }
      NSString* title = tab.title.length ? tab.title : tab.url;
      NSMenuItem* item =
          [menu addItemWithTitle:title.length ? title : @"New Tab"
                          action:@selector(hiddenTabChosen:)
                   keyEquivalent:@""];
      item.target = self;
      item.tag = static_cast<NSInteger>(tab.tabId);
      NSImage* icon = [tab.favicon copy];
      icon.size = NSMakeSize(16, 16);
      item.image = icon;
    }
  }
  [menu popUpMenuPositioningItem:nil
                      atLocation:NSMakePoint(0, NSMaxY(sender.bounds) + 4)
                          inView:sender];
}

- (void)hiddenTabChosen:(NSMenuItem*)item {
  [_delegate tabStripDidSelectTab:static_cast<brouk::TabId>(item.tag)];
}

- (nullable BRTabView*)viewOfTab:(brouk::TabId)tabId {
  for (BRTabView* view in _tabViews) {
    if (view.tabId == tabId) {
      return view;
    }
  }
  return nil;
}

- (BOOL)isPinned:(brouk::TabId)tabId {
  for (BRTabGroupInfo* group in _groups) {
    for (NSUInteger i = 0; i < group.tabs.count; ++i) {
      if (group.tabs[i].tabId == tabId) {
        return i < group.pinnedCount;
      }
    }
  }
  return NO;
}

// The tab's right-click menu; each item carries the tab's id in its tag.
- (nullable NSMenu*)menuForTabView:(BRTabView*)tabView {
  BRTab* tab = _tabsById[@(tabView.tabId)];
  if (!tab) {
    return nil;
  }
  // How many tabs each "Close …" item would close (its group, unpinned).
  NSUInteger left = 0;
  NSUInteger right = 0;
  BRTabGroupInfo* group = [self groupOfTab:tabView.tabId];
  BOOL seen = NO;
  for (NSUInteger i = 0; i < group.tabs.count; ++i) {
    if (group.tabs[i].tabId == tabView.tabId) {
      seen = YES;
    } else if (i >= group.pinnedCount) {
      ++(seen ? right : left);
    }
  }
  NSMenu* menu = [[NSMenu alloc] initWithTitle:@""];
  menu.autoenablesItems = NO;
  auto add = ^(NSString* title, SEL action, BOOL enabled) {
    NSMenuItem* item = [menu addItemWithTitle:title
                                       action:action
                                keyEquivalent:@""];
    item.target = self;
    item.tag = static_cast<NSInteger>(tabView.tabId);
    item.enabled = enabled;
  };
  // Chrome's tab menu; "Close …" items act inside the tab's profile group.
  add(@"New Tab to the Right", @selector(menuNewTabToTheRight:), YES);
  [menu addItem:NSMenuItem.separatorItem];
  add(@"Reload", @selector(menuReload:), YES);
  add(@"Duplicate", @selector(menuDuplicate:), YES);
  NSMenuItem* move = [menu addItemWithTitle:@"Move Tab to Another Window"
                                     action:nil
                              keyEquivalent:@""];
  move.submenu = [self moveMenuForTabs:std::vector<brouk::TabId>{tabView.tabId}
                             newWindow:[self tabCount] > 1];
  add([self isPinned:tabView.tabId] ? @"Unpin Tab" : @"Pin Tab",
      @selector(menuTogglePin:), YES);
  add(tab.isMuted ? @"Unmute Tab" : @"Mute Tab", @selector(menuToggleMute:),
      YES);
  // Task manager (020).
  add(tab.isPaused ? @"Resume Tab" : @"Pause Tab", @selector(menuTogglePause:),
      tab.isPaused || (tab.browser && !tab.isInternalPage && !tab.hasCrashed));
  add(@"Show in Task Manager", @selector(menuShowInTaskManager:), YES);
  [menu addItem:NSMenuItem.separatorItem];
  add(@"Close Tab", @selector(menuClose:), YES);
  add(@"Close Other Tabs", @selector(menuCloseOthers:), left + right > 0);
  add(@"Close Tabs to the Left", @selector(menuCloseLeft:), left > 0);
  add(@"Close Tabs to the Right", @selector(menuCloseRight:), right > 0);
  return menu;
}

- (void)menuNewTabToTheRight:(NSMenuItem*)item {
  [_delegate tabStripDidRequestNewTabAfter:static_cast<brouk::TabId>(item.tag)];
}

- (void)menuDuplicate:(NSMenuItem*)item {
  [_delegate tabStripDidDuplicateTab:static_cast<brouk::TabId>(item.tag)];
}

- (void)menuCloseOthers:(NSMenuItem*)item {
  [_delegate tabStripDidCloseTabs:brouk::TabStripModel::CloseScope::kOthers
                          fromTab:static_cast<brouk::TabId>(item.tag)];
}

- (void)menuCloseLeft:(NSMenuItem*)item {
  [_delegate tabStripDidCloseTabs:brouk::TabStripModel::CloseScope::kLeft
                          fromTab:static_cast<brouk::TabId>(item.tag)];
}

- (void)menuCloseRight:(NSMenuItem*)item {
  [_delegate tabStripDidCloseTabs:brouk::TabStripModel::CloseScope::kRight
                          fromTab:static_cast<brouk::TabId>(item.tag)];
}

- (void)menuReload:(NSMenuItem*)item {
  [_delegate tabStripDidReloadTab:static_cast<brouk::TabId>(item.tag)];
}

- (void)menuTogglePin:(NSMenuItem*)item {
  auto tabId = static_cast<brouk::TabId>(item.tag);
  [_delegate tabStripDidSetPinned:![self isPinned:tabId] tab:tabId];
}

- (void)menuToggleMute:(NSMenuItem*)item {
  [_delegate tabStripDidToggleMute:static_cast<brouk::TabId>(item.tag)];
}

- (void)menuTogglePause:(NSMenuItem*)item {
  [_delegate tabStripDidTogglePause:static_cast<brouk::TabId>(item.tag)];
}

- (void)menuShowInTaskManager:(NSMenuItem*)item {
  [_delegate tabStripDidShowInTaskManager:static_cast<brouk::TabId>(item.tag)];
}

- (void)menuClose:(NSMenuItem*)item {
  [_delegate tabStripDidCloseTab:static_cast<brouk::TabId>(item.tag)];
}

- (nullable BRTabGroupInfo*)groupOfTab:(brouk::TabId)tabId {
  for (BRTabGroupInfo* group in _groups) {
    for (BRTab* tab in group.tabs) {
      if (tab.tabId == tabId) {
        return group;
      }
    }
  }
  return nil;
}

// The group whose area (label to "+") is under `x`, or the nearest one.
- (nullable BRTabGroupInfo*)groupAtX:(CGFloat)x {
  BRTabGroupInfo* nearest = nil;
  CGFloat best = CGFLOAT_MAX;
  for (BRTabGroupInfo* group in _groups) {
    CGFloat start = NSMinX(_labels[group.profileId].frame);
    CGFloat end = NSMaxX(_plusButtons[group.profileId].frame);
    if (x >= start && x <= end) {
      return group;
    }
    CGFloat distance = std::min(std::fabs(x - start), std::fabs(x - end));
    if (distance < best) {
      best = distance;
      nearest = group;
    }
  }
  return nearest;
}

- (NSUInteger)tabCount {
  NSUInteger count = 0;
  for (BRTabGroupInfo* group in _groups) {
    count += group.tabs.count;
  }
  return count;
}

- (BOOL)isOutside:(NSPoint)point {
  return point.y < -kDetachDistance ||
         point.y > self.bounds.size.height + kDetachDistance;
}

// Hands a drag that left the strip to the delegate (026). `start` is where
// the mouse went down, in strip coordinates.
- (void)dragOutTabs:(const std::vector<brouk::TabId>&)tabIds
            profile:(NSString*)profileId
              group:(BOOL)group
               view:(NSView*)view
              start:(NSPoint)start {
  NSImage* image = SnapshotOf(view);
  // The image is not flipped: its origin is at the bottom left.
  NSPoint grab =
      NSMakePoint(start.x - NSMinX(view.frame), NSMaxY(view.frame) - start.y);
  self.needsLayout = YES;
  [_delegate tabStripDidDragOutTabs:tabIds
                            profile:profileId
                              group:group
                              image:image
                               grab:grab];
}

// Click selects; a horizontal drag moves the tab (the dragged tab follows
// the mouse). Dropped in its own group, the slot under its centre is the new
// position; dropped on another profile's group, the delegate reopens it
// there. Dragged above or below the strip, or the window's only tab, it
// leaves the strip (026).
- (void)tabViewMouseDown:(BRTabView*)tabView event:(NSEvent*)event {
  [_delegate tabStripDidSelectTab:tabView.tabId];

  NSPoint start = [self convertPoint:event.locationInWindow fromView:nil];
  NSRect startFrame = tabView.frame;
  BOOL onlyTab = [self tabCount] == 1;
  BOOL dragging = NO;
  while (true) {
    NSEvent* next =
        [self.window nextEventMatchingMask:NSEventMaskLeftMouseDragged |
                                           NSEventMaskLeftMouseUp];
    NSPoint p = [self convertPoint:next.locationInWindow fromView:nil];
    CGFloat dx = p.x - start.x;
    if (next.type == NSEventTypeLeftMouseUp) {
      break;
    }
    if (!dragging && std::fabs(dx) < kDragThreshold &&
        std::fabs(p.y - start.y) < kDragThreshold) {
      continue;
    }
    BRTabGroupInfo* group = [self groupOfTab:tabView.tabId];
    if (group && (onlyTab || [self isOutside:p])) {
      [self dragOutTabs:std::vector<brouk::TabId>{tabView.tabId}
                profile:group.profileId
                  group:NO
                   view:tabView
                  start:start];
      return;
    }
    if (!dragging && std::fabs(dx) < kDragThreshold) {
      continue;
    }
    dragging = YES;
    NSRect f = startFrame;
    f.origin.x = std::clamp(startFrame.origin.x + dx, _leadingInset,
                            NSMaxX(self.bounds) - f.size.width);
    tabView.frame = f;
    [tabView.superview addSubview:tabView
                       positioned:NSWindowAbove
                       relativeTo:nil];
  }
  if (!dragging) {
    return;
  }
  CGFloat center = NSMidX(tabView.frame);
  BRTabGroupInfo* source = [self groupOfTab:tabView.tabId];
  BRTabGroupInfo* target = [self groupAtX:center];
  self.needsLayout = YES;
  if (!source || !target) {
    return;
  }
  if (![target.profileId isEqualToString:source.profileId]) {
    [_delegate tabStripDidDropTab:tabView.tabId onProfile:target.profileId];
    return;
  }
  // Position among the group's other tabs: after the last shown tab left
  // of the drop point (hidden tabs keep their place).
  NSUInteger position = 0;
  NSUInteger other = 0;
  for (BRTab* tab in source.tabs) {
    if (tab.tabId == tabView.tabId) {
      continue;
    }
    ++other;
    BRTabView* view = [self viewOfTab:tab.tabId];
    if (view && !view.hidden && NSMidX(view.frame) < center) {
      position = other;
    }
  }
  [_delegate tabStripDidMoveTab:tabView.tabId
                        toIndex:source.startIndex + position];
}

#pragma mark - Moving groups and tabs (026)

- (nullable BRTabGroupInfo*)groupOfProfile:(NSString*)profileId {
  for (BRTabGroupInfo* group in _groups) {
    if ([group.profileId isEqualToString:profileId]) {
      return group;
    }
  }
  return nil;
}

- (std::vector<brouk::TabId>)tabIdsOfGroup:(BRTabGroupInfo*)group {
  std::vector<brouk::TabId> ids;
  for (BRTab* tab in group.tabs) {
    ids.push_back(tab.tabId);
  }
  return ids;
}

// The views drawn for a group: label, tabs, "N more", "+" and its line.
- (NSArray<NSView*>*)viewsOfGroup:(BRTabGroupInfo*)group {
  NSMutableArray<NSView*>* views = [NSMutableArray array];
  for (NSView* view in @[
         _labels[group.profileId] ?: NSNull.null,
         _plusButtons[group.profileId] ?: NSNull.null,
         _lines[group.profileId] ?: NSNull.null,
         _moreButtons[group.profileId] ?: NSNull.null
       ]) {
    if ([view isKindOfClass:NSView.class]) {
      [views addObject:view];
    }
  }
  for (BRTab* tab in group.tabs) {
    BRTabView* view = [self viewOfTab:tab.tabId];
    if (view) {
      [views addObject:view];
    }
  }
  return views;
}

// The middle of a group's area, from its label to its "+".
- (CGFloat)centerOfGroup:(BRTabGroupInfo*)group {
  return (NSMinX(_labels[group.profileId].frame) +
          NSMaxX(_plusButtons[group.profileId].frame)) /
         2;
}

// Click collapses or expands the group; a horizontal drag moves the whole
// group among the others (never after the default profile's group, which
// does not move); dragged above or below the strip, or holding all the
// window's tabs, the group leaves the strip.
- (void)groupLabelMouseDown:(BRGroupLabelView*)label event:(NSEvent*)event {
  BRTabGroupInfo* group = [self groupOfProfile:label.profileId];
  if (!group) {
    return;
  }
  BOOL isDefault = group == _groups.lastObject;
  BOOL wholeWindow =
      group.tabs.count > 0 && group.tabs.count == [self tabCount];
  NSPoint start = [self convertPoint:event.locationInWindow fromView:nil];
  NSArray<NSView*>* views = [self viewsOfGroup:group];
  NSMutableArray<NSValue*>* frames = [NSMutableArray array];
  for (NSView* view in views) {
    [frames addObject:[NSValue valueWithRect:view.frame]];
  }
  BOOL moved = NO;
  while (true) {
    NSEvent* next =
        [self.window nextEventMatchingMask:NSEventMaskLeftMouseDragged |
                                           NSEventMaskLeftMouseUp];
    if (next.type == NSEventTypeLeftMouseUp) {
      break;
    }
    NSPoint p = [self convertPoint:next.locationInWindow fromView:nil];
    CGFloat dx = p.x - start.x;
    if (!moved && std::fabs(dx) < kDragThreshold &&
        std::fabs(p.y - start.y) < kDragThreshold) {
      continue;
    }
    moved = YES;
    if (group.tabs.count > 0 && (wholeWindow || [self isOutside:p])) {
      [self dragOutTabs:[self tabIdsOfGroup:group]
                profile:group.profileId
                  group:YES
                   view:label
                  start:start];
      return;
    }
    if (isDefault) {
      continue;
    }
    for (NSUInteger i = 0; i < views.count; ++i) {
      NSRect f = frames[i].rectValue;
      f.origin.x += dx;
      views[i].frame = f;
      [self addSubview:views[i] positioned:NSWindowAbove relativeTo:nil];
    }
  }
  if (!moved) {
    [self groupLabelClicked:label];
    return;
  }
  self.needsLayout = YES;
  if (isDefault) {
    return;
  }
  CGFloat center = [self centerOfGroup:group];
  NSUInteger index = 0;
  for (BRTabGroupInfo* other in _groups) {
    if (other != group && other != _groups.lastObject &&
        [self centerOfGroup:other] < center) {
      ++index;
    }
  }
  [_delegate tabStripDidMoveGroup:group.profileId toIndex:index];
}

- (BRTabDropPlace*)dropPlaceForProfile:(NSString*)profileId
                               atPoint:(NSPoint)point
                             excluding:
                                 (const std::vector<brouk::TabId>&)excluded
                                 group:(BOOL)group {
  BRTabDropPlace* place = [[BRTabDropPlace alloc] init];
  CGFloat x = point.x;
  BRTabGroupInfo* own = [self groupOfProfile:profileId];
  BRTabGroupInfo* under = nil;
  // Where the group would go: before the first other group whose middle
  // is right of the mouse, at the latest before the default group.
  NSUInteger groupIndex = 0;
  BRTabGroupInfo* nextGroup = nil;
  for (BRTabGroupInfo* other in _groups) {
    NSRect label = _labels[other.profileId].frame;
    if (x >= NSMinX(label) &&
        x <= NSMaxX(_plusButtons[other.profileId].frame)) {
      under = other;
    }
    if (other == own) {
      continue;
    }
    BOOL isDefault = other == _groups.lastObject;
    if (!isDefault && [self centerOfGroup:other] < x) {
      ++groupIndex;
    } else if (!nextGroup) {
      nextGroup = other;
    }
  }
  place.groupIndex = groupIndex;
  CGFloat gapX =
      nextGroup ? NSMinX(_labels[nextGroup.profileId].frame) - kGroupGap / 2
                : x;
  // A group dragged inside its own window, or into a window without a
  // group of its profile, goes between groups.
  BOOL ownDragged =
      own && !excluded.empty() && own.tabs.count > 0 &&
      std::ranges::find(excluded, own.tabs.firstObject.tabId) != excluded.end();
  if (!own || (group && ownDragged)) {
    place.markX = gapX;
    place.position = 0;
    return place;
  }
  if (!group && under && under != own) {
    place.otherProfile = under.profileId;
    place.markX = NSMidX(_labels[under.profileId].frame);
    return place;
  }
  if (own.collapsed) {
    place.position = own.tabs.count;
    place.markX = NSMaxX(_labels[own.profileId].frame) + kLabelGap / 2;
    return place;
  }
  // After the last shown tab left of the mouse (hidden tabs keep their
  // place).
  NSUInteger position = 0;
  NSUInteger counted = 0;
  CGFloat mark = NSMaxX(_labels[own.profileId].frame) + kLabelGap / 2;
  for (BRTab* tab in own.tabs) {
    if (std::ranges::find(excluded, tab.tabId) != excluded.end()) {
      continue;
    }
    ++counted;
    BRTabView* view = [self viewOfTab:tab.tabId];
    if (view && !view.hidden && NSMidX(view.frame) < x) {
      position = counted;
      mark = NSMaxX(view.frame);
    }
  }
  place.position = position;
  place.markX = mark;
  return place;
}

- (void)showDropMarkAtX:(CGFloat)x {
  if (std::isnan(x)) {
    _dropMark.hidden = YES;
    return;
  }
  if (!_dropMark) {
    _dropMark = [[NSView alloc] initWithFrame:NSZeroRect];
    _dropMark.wantsLayer = YES;
    _dropMark.layer.backgroundColor = NSColor.controlAccentColor.CGColor;
    _dropMark.layer.cornerRadius = 1;
  }
  if (_dropMark.superview != self) {
    [self addSubview:_dropMark positioned:NSWindowAbove relativeTo:nil];
  }
  _dropMark.hidden = NO;
  _dropMark.frame = NSMakeRect(x - 1, 6, 2, self.bounds.size.height - 10);
}

- (void)setFadedTabs:(const std::vector<brouk::TabId>&)tabIds {
  _fadedTabs = tabIds;
  self.needsLayout = YES;
}

// "Move … to Another Window": New Window, then the other windows. Each
// item carries the tabs in its represented object and the window in its
// tag (0: a new window).
- (NSMenu*)moveMenuForTabs:(const std::vector<brouk::TabId>&)tabIds
                 newWindow:(BOOL)newWindow {
  NSMenu* menu = [[NSMenu alloc] initWithTitle:@""];
  menu.autoenablesItems = NO;
  NSMutableArray<NSNumber*>* ids = [NSMutableArray array];
  for (brouk::TabId tabId : tabIds) {
    [ids addObject:@(tabId)];
  }
  NSMenuItem* item = [menu addItemWithTitle:@"New Window"
                                     action:@selector(menuMoveToWindow:)
                              keyEquivalent:@""];
  item.target = self;
  item.tag = 0;
  item.representedObject = ids;
  item.enabled = newWindow;
  NSArray<BRWindowChoice*>* windows = [_delegate tabStripOtherWindows];
  if (windows.count > 0) {
    [menu addItem:NSMenuItem.separatorItem];
  }
  for (BRWindowChoice* window in windows) {
    NSMenuItem* choice = [menu addItemWithTitle:window.title
                                         action:@selector(menuMoveToWindow:)
                                  keyEquivalent:@""];
    choice.target = self;
    choice.tag = static_cast<NSInteger>(window.windowId);
    choice.representedObject = ids;
  }
  return menu;
}

- (void)menuMoveToWindow:(NSMenuItem*)item {
  std::vector<brouk::TabId> ids;
  for (NSNumber* tabId in item.representedObject) {
    ids.push_back(tabId.longLongValue);
  }
  [_delegate tabStripDidMoveTabs:ids toWindow:item.tag];
}

// Chrome's group menu, for profile groups: move the group's tabs to a new
// window or another window.
- (void)menuTunnelAction:(NSMenuItem*)item {
  NSString* profile = item.representedObject;
  if ([profile isKindOfClass:[NSString class]]) {
    [_delegate
        tabStripDidChooseTunnelAction:static_cast<BRTunnelAction>(item.tag)
                              profile:profile];
  }
}

- (nullable NSMenu*)menuForGroupLabel:(BRGroupLabelView*)label {
  BRTabGroupInfo* group = [self groupOfProfile:label.profileId];
  if (!group || group.tabs.count == 0) {
    return nil;
  }
  std::vector<brouk::TabId> ids = [self tabIdsOfGroup:group];
  BOOL others = group.tabs.count < [self tabCount];
  NSMenu* menu = [[NSMenu alloc] initWithTitle:@""];
  menu.autoenablesItems = NO;
  NSMenuItem* newWindow = [menu addItemWithTitle:@"Move Group to New Window"
                                          action:@selector(menuMoveToWindow:)
                                   keyEquivalent:@""];
  newWindow.target = self;
  newWindow.tag = 0;
  NSMutableArray<NSNumber*>* tabIds = [NSMutableArray array];
  for (brouk::TabId tabId : ids) {
    [tabIds addObject:@(tabId)];
  }
  newWindow.representedObject = tabIds;
  newWindow.enabled = others;
  NSMenuItem* another = [menu addItemWithTitle:@"Move Group to Another Window"
                                        action:nil
                                 keyEquivalent:@""];
  another.submenu = [self moveMenuForTabs:ids newWindow:others];
  if (group.tunnelState != BRTunnelStateNone) {
    [menu addItem:NSMenuItem.separatorItem];
    const BOOL running = group.tunnelState == BRTunnelStateConnecting ||
                         group.tunnelState == BRTunnelStateConnected;
    NSArray* items = running ? @[
      @[ @"Disconnect SSH Tunnel", @(BRTunnelActionDisconnect) ],
      @[ @"Reconnect SSH Tunnel", @(BRTunnelActionReconnect) ]
    ]
                             : @[ @[
                                 @"Connect SSH Tunnel", @(BRTunnelActionConnect)
                               ] ];
    items = [items arrayByAddingObject:@[
      @"Show SSH Tunnel Log", @(BRTunnelActionShowLog)
    ]];
    for (NSArray* entry in items) {
      NSMenuItem* item = [menu addItemWithTitle:entry[0]
                                         action:@selector(menuTunnelAction:)
                                  keyEquivalent:@""];
      item.target = self;
      item.tag = [entry[1] integerValue];
      item.representedObject = group.profileId;
    }
  }
  return menu;
}

@end
