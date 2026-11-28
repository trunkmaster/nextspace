/* Exercise the default text bindings through the focused NSTextView. */
#import <AppKit/AppKit.h>

static void press(NSTextView *editor, unichar character, NSUInteger modifiers)
{
  NSString *key = [NSString stringWithCharacters: &character length: 1];
  NSEvent *event = [NSEvent keyEventWithType: NSKeyDown
    location: NSZeroPoint modifierFlags: modifiers timestamp: 0
    windowNumber: [[editor window] windowNumber] context: nil characters: key
    charactersIgnoringModifiers: key isARepeat: NO keyCode: 0];
  [editor keyDown: event];
}

static void reset(NSTextView *editor, NSString *text, NSUInteger caret)
{
  [editor setString: text];
  [editor setSelectedRange: NSMakeRange(caret, 0)];
}

static void expect(NSTextView *editor, const char *name, NSString *text,
                   NSUInteger start, NSUInteger length)
{
  NSRange selection = [editor selectedRange];
  if (!NSEqualRanges(selection, NSMakeRange(start, length))
      || ![[editor string] isEqualToString: text])
    {
      NSLog(@"%s: got %@ in %@", name, NSStringFromRange(selection), [editor string]);
      exit(1);
    }
}

int main(void)
{
  NSAutoreleasePool *pool = [NSAutoreleasePool new];
  [NSApplication sharedApplication];
  NSRect frame = NSMakeRect(0, 0, 400, 180);
  NSWindow *window = [[NSWindow alloc] initWithContentRect: frame
    styleMask: NSTitledWindowMask backing: NSBackingStoreBuffered defer: NO];
  NSTextView *editor = [[NSTextView alloc] initWithFrame: frame];
  [window setContentView: editor];
  [window makeFirstResponder: editor];
  NSString *text = @"first line\nalpha beta gamma\nlast line";
  const NSUInteger command = NSCommandKeyMask, option = NSAlternateKeyMask;
  const NSUInteger control = NSControlKeyMask, shift = NSShiftKeyMask;
  const struct {
    const char *name;
    unichar key;
    NSUInteger modifiers, start, length;
  } navigation[] = {
    {"Command+Left", NSLeftArrowFunctionKey, command, 11, 0},
    {"Command+Right", NSRightArrowFunctionKey, command, 27, 0},
    {"Command+Up", NSUpArrowFunctionKey, command, 0, 0},
    {"Command+Down", NSDownArrowFunctionKey, command, 37, 0},
    {"Command+Shift+Left", NSLeftArrowFunctionKey, command | shift, 11, 8},
    {"Command+Shift+Right", NSRightArrowFunctionKey, command | shift, 19, 8},
    {"Command+Shift+Up", NSUpArrowFunctionKey, command | shift, 0, 19},
    {"Command+Shift+Down", NSDownArrowFunctionKey, command | shift, 19, 18},
    {"Option+Left", NSLeftArrowFunctionKey, option, 17, 0},
    {"Option+Right", NSRightArrowFunctionKey, option, 21, 0},
    {"Option+Up", NSUpArrowFunctionKey, option, 11, 0},
    {"Option+Down", NSDownArrowFunctionKey, option, 27, 0},
    {"Option+Shift+Left", NSLeftArrowFunctionKey, option | shift, 17, 2},
    {"Option+Shift+Right", NSRightArrowFunctionKey, option | shift, 19, 2},
    {"Option+Shift+Up", NSUpArrowFunctionKey, option | shift, 11, 8},
    {"Option+Shift+Down", NSDownArrowFunctionKey, option | shift, 19, 8},
    {"Shift+Left", NSLeftArrowFunctionKey, shift, 18, 1},
    {"Control+Shift+A", 'A', control | shift, 11, 8},
    {"Home scrolls without moving the caret", NSHomeFunctionKey, 0, 19, 0},
    {"End scrolls without moving the caret", NSEndFunctionKey, 0, 19, 0},
    {"Shift+Home selects to document start", NSHomeFunctionKey, shift, 0, 19},
    {"Shift+End selects to document end", NSEndFunctionKey, shift, 19, 18},
  };
  for (NSUInteger index = 0; index < sizeof(navigation) / sizeof(*navigation); index++)
    {
      reset(editor, text, 19);
      press(editor, navigation[index].key, navigation[index].modifiers);
      expect(editor, navigation[index].name, text, navigation[index].start, navigation[index].length);
    }

  reset(editor, text, 19);
  press(editor, NSUpArrowFunctionKey, option | shift);
  press(editor, NSUpArrowFunctionKey, option | shift);
  expect(editor, "repeat Option+Shift+Up", text, 0, 19);
  reset(editor, text, 19);
  press(editor, NSDownArrowFunctionKey, option | shift);
  press(editor, NSDownArrowFunctionKey, option | shift);
  expect(editor, "repeat Option+Shift+Down", text, 19, 18);

  reset(editor, text, 19);
  press(editor, NSDeleteCharacter, command);
  expect(editor, "Command+Backspace", @"first line\nta gamma\nlast line", 11, 0);
  reset(editor, text, 19);
  press(editor, NSDeleteCharacter, option);
  expect(editor, "Option+Backspace", @"first line\nalpha ta gamma\nlast line", 17, 0);
  reset(editor, text, 19);
  press(editor, NSDeleteFunctionKey, option);
  expect(editor, "Option+Forward Delete", @"first line\nalpha be gamma\nlast line", 19, 0);
  reset(editor, @"café", 4);
  press(editor, NSDeleteCharacter, control);
  expect(editor, "Control+Backspace removes the accent", @"cafe", 4, 0);
  reset(editor, @"\U0001D15E", 2);
  press(editor, NSDeleteCharacter, control);
  expect(editor, "Control+Backspace preserves a supplementary base character", @"\U0001D157", 2, 0);
  reset(editor, text, 19);
  press(editor, 'k', control);
  expect(editor, "Control+K kills to paragraph end", @"first line\nalpha be\nlast line", 19, 0);
  press(editor, 'y', control);
  expect(editor, "Control+Y restores the kill", text, 27, 0);
  press(editor, 'j', command);
  expect(editor, "unbound Command keys do not insert text", text, 27, 0);

  NSTextField *field = [[NSTextField alloc] initWithFrame: NSMakeRect(10, 10, 300, 26)];
  [window setContentView: field];
  [field setStringValue: @"alpha beta gamma"];
  [field selectText: nil];
  NSTextView *fieldEditor = (NSTextView *)[field currentEditor];
  if (fieldEditor == nil)
    {
      NSLog(@"The field did not acquire its native editor");
      return 1;
    }
  [fieldEditor setSelectedRange: NSMakeRange(8, 0)];
  press(fieldEditor, NSRightArrowFunctionKey, command | shift);
  expect(fieldEditor, "Command+Shift+Right in a field", @"alpha beta gamma", 8, 8);
  [fieldEditor setSelectedRange: NSMakeRange(8, 0)];
  press(fieldEditor, NSDeleteCharacter, option);
  expect(fieldEditor, "Option+Backspace in a field", @"alpha ta gamma", 6, 0);
  [field release];
  [editor release];
  [window release];
  [pool drain];
  puts("Command, Option, Control and selection in a native text editor passed");
  return 0;
}
