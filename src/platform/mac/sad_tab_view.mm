#import "platform/mac/sad_tab_view.h"

#include <algorithm>
#include <cmath>

@implementation BRSadTabView {
  NSArray<void (^)(void)>* _actions;
  NSStackView* _stack;
}

- (instancetype)initWithMessage:(NSString*)message
                      errorCode:(NSString*)errorCode
                         reload:(void (^)(void))reload {
  return [self initWithTitle:@"Aw, Snap!"
                     message:message
                   errorCode:errorCode
                      symbol:@"exclamationmark.triangle"
                buttonTitles:@[ @"Reload" ]
                     actions:@[ reload ]
          accessibilityLabel:@"This page crashed"];
}

- (instancetype)initWithTitle:(NSString*)titleText
                      message:(NSString*)message
                    errorCode:(NSString*)errorCode
                       symbol:(NSString*)symbol
                 buttonTitles:(NSArray<NSString*>*)buttonTitles
                      actions:(NSArray<void (^)(void)>*)actions
           accessibilityLabel:(NSString*)accessibilityLabel {
  if ((self = [super initWithFrame:NSZeroRect])) {
    _actions = [actions copy];
    self.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;

    NSImage* image =
        [NSImage imageWithSystemSymbolName:symbol accessibilityDescription:nil]
            ?: [NSImage imageWithSystemSymbolName:@"exclamationmark.triangle"
                         accessibilityDescription:nil];
    NSImageView* icon = [NSImageView imageViewWithImage:image];
    icon.symbolConfiguration = [NSImageSymbolConfiguration
        configurationWithPointSize:44
                            weight:NSFontWeightLight];
    icon.contentTintColor = NSColor.secondaryLabelColor;

    NSTextField* title = [NSTextField wrappingLabelWithString:titleText];
    title.font = [NSFont systemFontOfSize:22 weight:NSFontWeightSemibold];
    NSTextField* text = [NSTextField wrappingLabelWithString:message];
    text.textColor = NSColor.secondaryLabelColor;
    text.selectable = YES;
    NSTextField* code = [NSTextField labelWithString:errorCode];
    code.font = [NSFont systemFontOfSize:11];
    code.textColor = NSColor.tertiaryLabelColor;
    code.hidden = errorCode.length == 0;

    NSMutableArray<NSView*>* buttons = [NSMutableArray array];
    for (NSUInteger i = 0; i < buttonTitles.count && i < _actions.count; ++i) {
      NSButton* button = [NSButton buttonWithTitle:buttonTitles[i]
                                            target:self
                                            action:@selector(buttonClicked:)];
      button.tag = static_cast<NSInteger>(i);
      if (i == 0) {
        button.keyEquivalent = @"\r";
      }
      [buttons addObject:button];
    }
    NSStackView* row = [NSStackView stackViewWithViews:buttons];
    row.orientation = NSUserInterfaceLayoutOrientationHorizontal;
    row.spacing = 8;

    _stack = [NSStackView stackViewWithViews:@[ icon, title, text, code, row ]];
    _stack.orientation = NSUserInterfaceLayoutOrientationVertical;
    _stack.alignment = NSLayoutAttributeLeading;
    _stack.spacing = 10;
    [_stack setCustomSpacing:24 afterView:code];
    [self addSubview:_stack];
    self.accessibilityLabel = accessibilityLabel;
  }
  return self;
}

- (void)drawRect:(NSRect)dirtyRect {
  // Fill only our bounds (views do not clip to bounds since macOS 14).
  [NSColor.windowBackgroundColor setFill];
  NSRectFill(self.bounds);
}

- (void)layout {
  [super layout];
  NSRect b = self.bounds;
  CGFloat width = std::min<CGFloat>(480, b.size.width - 40);
  NSSize size = [_stack fittingSize];
  _stack.frame = NSMakeRect(std::floor((b.size.width - width) / 2),
                            std::floor((b.size.height - size.height) * 0.55),
                            width, size.height);
}

- (void)buttonClicked:(NSButton*)sender {
  const NSInteger index = sender.tag;
  if (index >= 0 && static_cast<NSUInteger>(index) < _actions.count) {
    _actions[static_cast<NSUInteger>(index)]();
  }
}

@end
