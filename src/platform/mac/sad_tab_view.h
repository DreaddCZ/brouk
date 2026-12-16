// Crash page shown over a tab whose renderer process is gone, like Chrome's
// "Aw, Snap!" page (012), and Brouk's other pages shown instead of a page
// that could not load (a proxy that cannot be reached, 017). Native, so a
// web page can never imitate it. Main thread only.

#import <Cocoa/Cocoa.h>

NS_ASSUME_NONNULL_BEGIN

@interface BRSadTabView : NSView

// The crash page. `errorCode` is shown small below the message (empty: not
// shown).
- (instancetype)initWithMessage:(NSString*)message
                      errorCode:(NSString*)errorCode
                         reload:(void (^)(void))reload;

// Any such page: a title, a message, and buttons from left to right with
// their actions; the first is the default (Return). `symbol` is an SF
// Symbol's name.
- (instancetype)initWithTitle:(NSString*)title
                      message:(NSString*)message
                    errorCode:(NSString*)errorCode
                       symbol:(NSString*)symbol
                 buttonTitles:(NSArray<NSString*>*)buttonTitles
                      actions:(NSArray<void (^)(void)>*)actions
           accessibilityLabel:(NSString*)accessibilityLabel;

@end

NS_ASSUME_NONNULL_END
