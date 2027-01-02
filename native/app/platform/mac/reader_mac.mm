#import "platform/mac/reader_mac.h"

#include <algorithm>

#include "core/ui/reader.h"

using fn::ui::Reader;
using fn::ui::ReaderNode;
using fn::ui::Role;

static NSString* words(const std::string& s) { return [NSString stringWithUTF8String:s.c_str()] ?: @""; }

@class FNElement;
@interface FNReader ()
- (Reader*)reader;
- (NSView*)view;
- (FNElement*)element:(int)number;
- (NSArray*)elements:(const std::vector<int>&)numbers;
@end

// One control. It keeps nothing but its number: every answer is looked up when it is asked for.
@interface FNElement : NSAccessibilityElement
@property(nonatomic, weak) FNReader* owner;
@property(nonatomic) int number;
@end

@implementation FNElement
- (const ReaderNode*)node { Reader* r = [self.owner reader]; return r ? r->node(self.number) : nullptr; }
- (BOOL)isAccessibilityElement { return [self node] != nullptr; }
- (NSAccessibilityRole)accessibilityRole {
  const ReaderNode* n = [self node];
  if (!n) return NSAccessibilityUnknownRole;
  switch (n->role) {
    case Role::Group: case Role::Window: return NSAccessibilityGroupRole;
    case Role::Menu: return NSAccessibilityMenuRole;
    case Role::MenuItem: return NSAccessibilityMenuItemRole;
    case Role::Switch: return NSAccessibilityCheckBoxRole;
    case Role::Slider: return NSAccessibilitySliderRole;
    case Role::Field: return NSAccessibilityTextFieldRole;
    case Role::Button: case Role::Row: return n->on < 0 ? NSAccessibilityButtonRole : NSAccessibilityCheckBoxRole;
    default: return NSAccessibilityStaticTextRole;
  }
}
- (NSAccessibilitySubrole)accessibilitySubrole {
  const ReaderNode* n = [self node];
  return n && n->role == Role::Button && n->on >= 0 ? NSAccessibilityToggleSubrole : nil;
}
- (NSString*)accessibilityRoleDescription { return NSAccessibilityRoleDescription(self.accessibilityRole, self.accessibilitySubrole); }
- (NSString*)accessibilityLabel {
  const ReaderNode* n = [self node];
  if (!n) return nil;
  if (n->role == Role::Text) return nil;  // a text is its value
  // a button has no value of its own to read out, so what it stands at is part of its name
  const bool more = !n->value.empty() && (n->role == Role::Row || n->role == Role::MenuItem || (n->role == Role::Button && n->on < 0));
  return words(more ? n->name + ", " + n->value : n->name);
}
- (id)accessibilityValue {
  const ReaderNode* n = [self node];
  if (!n) return nil;
  if (n->role == Role::Text) return words(n->value.empty() ? n->name : n->name + ", " + n->value);
  if (n->on >= 0) return @(n->on);
  if (n->role == Role::Slider || n->role == Role::Field) return words(n->value);
  return nil;
}
- (NSString*)accessibilityValueDescription {
  const ReaderNode* n = [self node];
  return n && n->role == Role::Slider ? words(n->value) : nil;
}
- (NSString*)accessibilityHelp { const ReaderNode* n = [self node]; return n && !n->help.empty() ? words(n->help) : nil; }
- (NSString*)accessibilityIdentifier { return [NSString stringWithFormat:@"fortuan-%d", self.number]; }
- (BOOL)isAccessibilityEnabled { const ReaderNode* n = [self node]; return n && n->enabled; }
- (BOOL)isAccessibilitySelected { const ReaderNode* n = [self node]; return n && n->chosen; }
- (BOOL)isAccessibilityFocused { Reader* r = [self.owner reader]; return r && r->focus() == self.number; }
- (void)setAccessibilityFocused:(BOOL)on { if (Reader* r = [self.owner reader]; r && on) r->focusOn(self.number); }
- (NSRect)accessibilityFrame {
  const ReaderNode* n = [self node];
  NSView* v = [self.owner view];
  if (!n || !v.window) return NSZeroRect;
  const NSRect r = NSMakeRect(n->rect.left(), n->rect.top(), n->rect.width(), n->rect.height());  // the view is flipped, as the core counts
  return [v.window convertRectToScreen:[v convertRect:r toView:nil]];
}
- (id)accessibilityParent {
  const ReaderNode* n = [self node];
  if (n && n->parent) return [self.owner element:n->parent];
  return [self.owner view];
}
- (id)accessibilityWindow { return [self.owner view].window; }
- (id)accessibilityTopLevelUIElement { return [self.owner view].window; }
- (NSArray*)accessibilityChildren { const ReaderNode* n = [self node]; return n ? [self.owner elements:n->kids] : @[]; }
- (id)accessibilityHitTest:(NSPoint)p { return [self.owner hit:p] ?: self; }

// a press can open a question that waits for its answer: it runs after VoiceOver has its reply
- (BOOL)accessibilityPerformPress {
  const ReaderNode* n = [self node];
  if (!n || !n->enabled || !(n->presses || n->focusable)) return NO;
  FNReader* o = self.owner;
  const int k = self.number;
  dispatch_async(dispatch_get_main_queue(), ^{ if (Reader* r = [o reader]) r->press(k); });
  return YES;
}
- (BOOL)accessibilityPerformPick { return [self accessibilityPerformPress]; }
- (BOOL)accessibilityPerformShowMenu {
  if (![self node]) return NO;
  FNReader* o = self.owner;
  const int k = self.number;
  dispatch_async(dispatch_get_main_queue(), ^{ if (Reader* r = [o reader]) r->menu(k); });
  return YES;
}
- (BOOL)accessibilityPerformIncrement { Reader* r = [self.owner reader]; return r && r->step(self.number, 1); }
- (BOOL)accessibilityPerformDecrement { Reader* r = [self.owner reader]; return r && r->step(self.number, -1); }
- (BOOL)isAccessibilitySelectorAllowed:(SEL)s {
  const ReaderNode* n = [self node];
  if (!n) return NO;
  if (s == @selector(accessibilityPerformPress)) return n->presses;
  if (s == @selector(accessibilityPerformPick)) return n->role == Role::MenuItem;
  if (s == @selector(accessibilityPerformIncrement) || s == @selector(accessibilityPerformDecrement)) return n->steps;
  if (s == @selector(accessibilityPerformShowMenu)) return n->presses || n->steps;
  if (s == @selector(setAccessibilityFocused:)) return n->focusable;
  if (s == @selector(setAccessibilityValue:)) return NO;
  return [super isAccessibilitySelectorAllowed:s];
}
@end

@implementation FNReader {
  __weak NSView* _view;
  Reader* _reader;
  NSMutableDictionary<NSNumber*, FNElement*>* _made;
}
- (instancetype)initWithView:(NSView*)view reader:(Reader*)reader {
  if ((self = [super init])) {
    _view = view;
    _reader = reader;
    _made = [NSMutableDictionary dictionary];
    __weak FNReader* me = self;
    reader->tell = [me](Reader::Told what, int n, const std::string& text) { [me told:what number:n text:text]; };
    [NSWorkspace.sharedWorkspace addObserver:self forKeyPath:@"voiceOverEnabled"
                                     options:NSKeyValueObservingOptionInitial | NSKeyValueObservingOptionNew context:nil];
  }
  return self;
}
- (void)observeValueForKeyPath:(NSString*)path ofObject:(id)o change:(NSDictionary*)c context:(void*)x {
  dispatch_async(dispatch_get_main_queue(), ^{ if (Reader* r = [self reader]) r->listening = NSWorkspace.sharedWorkspace.voiceOverEnabled; });
}
- (void)gone {
  if (!_reader) return;
  [NSWorkspace.sharedWorkspace removeObserver:self forKeyPath:@"voiceOverEnabled"];
  _reader->tell = nullptr;
  _reader = nullptr;
}
- (Reader*)reader { return _reader; }
- (NSView*)view { return _view; }
- (FNElement*)element:(int)n {
  FNElement* e = _made[@(n)];
  if (e) return e;
  if (_made.count > 4000)  // the ones whose control is gone
    for (NSNumber* k in _made.allKeys) if (!_reader || !_reader->node(k.intValue)) [_made removeObjectForKey:k];
  e = [[FNElement alloc] init];
  e.owner = self;
  e.number = n;
  _made[@(n)] = e;
  return e;
}
- (NSArray*)elements:(const std::vector<int>&)numbers {
  const std::vector<int> all = numbers;  // the list may be made anew meanwhile
  NSMutableArray* a = [NSMutableArray arrayWithCapacity:all.size()];
  for (int n : all) [a addObject:[self element:n]];
  return a;
}
- (NSArray*)children { return _reader ? [self elements:_reader->top()] : @[]; }
- (id)focused {
  const int n = _reader ? _reader->focus() : 0;
  return n ? [self element:n] : nil;
}
- (id)hit:(NSPoint)p {
  NSView* v = _view;
  if (!_reader || !v.window) return nil;
  const NSPoint q = [v convertPoint:[v.window convertPointFromScreen:p] fromView:nil];
  const int n = _reader->at({(float)q.x, (float)q.y});
  return n ? [self element:n] : nil;
}
- (void)told:(Reader::Told)what number:(int)n text:(const std::string&)text {
  NSView* v = _view;
  if (!v) return;
  switch (what) {
    case Reader::Told::Focus:
      if (v.window.isKeyWindow) NSAccessibilityPostNotification(n ? (id)[self element:n] : (id)v, NSAccessibilityFocusedUIElementChangedNotification);
      break;
    case Reader::Told::Value: NSAccessibilityPostNotification([self element:n], NSAccessibilityValueChangedNotification); break;
    case Reader::Told::Layout: NSAccessibilityPostNotification(v, NSAccessibilityLayoutChangedNotification); break;
    case Reader::Told::Say:
      NSAccessibilityPostNotificationWithUserInfo(NSApp.mainWindow ?: (id)NSApp, NSAccessibilityAnnouncementRequestedNotification,
                                                  @{NSAccessibilityAnnouncementKey : words(text), NSAccessibilityPriorityKey : @(NSAccessibilityPriorityMedium)});
      break;
  }
}

- (void)count:(NSArray*)list into:(int*)k names:(NSMutableArray*)names {
  for (FNElement* e in list) {
    ++k[0];
    NSString* role = e.accessibilityRole;
    NSString* name = [role isEqualToString:NSAccessibilityStaticTextRole] ? e.accessibilityValue : e.accessibilityLabel;
    if (name.length) ++k[1];
    if ([role isEqualToString:NSAccessibilityButtonRole]) ++k[2];
    if (!name.length && e.isAccessibilityElement && ![role isEqualToString:NSAccessibilityGroupRole]) ++k[3];
    if (NSIsEmptyRect(e.accessibilityFrame)) ++k[4];
    if (name.length && names.count < 40) [names addObject:name];
    [self count:e.accessibilityChildren into:k names:names];
  }
}
- (std::string)check {
  // from the window down, the way the system comes in
  int k[5] = {};
  NSMutableArray* names = [NSMutableArray array];
  NSView* v = _view;
  const BOOL there = [NSAccessibilityUnignoredChildren(@[ v ]) count] > 0;
  [self count:v.accessibilityChildren into:k names:names];
  // and once through a point: something named stands in the middle of the window
  const NSPoint mid = [v.window convertPointToScreen:[v convertPoint:NSMakePoint(NSMidX(v.bounds), NSMidY(v.bounds)) toView:nil]];
  const BOOL hit = [self hit:mid] != nil;
  NSData* j = [NSJSONSerialization dataWithJSONObject:@{@"elements" : @(k[0]), @"named" : @(k[1]), @"buttons" : @(k[2]), @"withoutName" : @(k[3]), @"withoutPlace" : @(k[4]),
                                                        @"reached" : @(there), @"byPoint" : @(hit), @"names" : names} options:0 error:nil];
  return std::string((const char*)j.bytes, j.length);
}
@end
