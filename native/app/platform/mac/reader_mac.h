// Fortuan Native (Mac): the bridge from core/ui/reader.h to VoiceOver (NSAccessibility).
#pragma once
#import <Cocoa/Cocoa.h>

#include <string>

namespace fn::ui { class Reader; }

// What the app's one view answers for: every control in it is an element of its own. Made with the first question or when
// VoiceOver is switched on; until then it is one object that does nothing.
@interface FNReader : NSObject
- (instancetype)initWithView:(NSView*)view reader:(fn::ui::Reader*)reader;
- (NSArray*)children;                  // the outermost elements
- (id)hit:(NSPoint)screenPoint;        // nil = nothing there
- (id)focused;                         // nil = nothing
- (void)gone;                          // the window closes
// the window check: every element's words as the system gets them; JSON
- (std::string)check;
@end
