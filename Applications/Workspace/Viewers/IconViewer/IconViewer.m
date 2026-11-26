/* -*- mode: objc -*- */
//
// Project: Workspace
//
// Description: Icon Viewer.
//
// Copyright (C) 2018 Sergii Stoian
//
// This application is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public
// License as published by the Free Software Foundation; either
// version 2 of the License, or (at your option) any later version.
//
// This application is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
// Library General Public License for more details.
//
// You should have received a copy of the GNU General Public
// License along with this library; if not, write to the Free
// Software Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA 02111 USA.
//

#import <DesktopKit/DesktopKit.h>
#import <SystemKit/OSEDefaults.h>
#import <SystemKit/OSEFileManager.h>

#import <Viewers/FileViewer.h>
#import <Viewers/PathIcon.h>
#import <Viewers/PathView.h>
#import "Controller+NSWorkspace.h"
#import "IconViewer.h"

//=============================================================================
#pragma mark - ViewerItemLoader implementation
//=============================================================================
@implementation ViewerItemsLoader

- (id)initWithIconView:(WMIconView *)view
                  path:(NSString *)dirPath
              contents:(NSArray *)dirContents
             selection:(NSArray *)filenames
      desktopLaunchers:(NSDictionary *)launchers
                update:(BOOL)toUpdate
               animate:(BOOL)isDrawAnimation
{
  [super init];

  if (self != nil) {
    iconView = view;
    directoryPath = [[NSString alloc] initWithString:dirPath];
    directoryContents = [dirContents mutableCopy];
    selectedFiles = [[NSArray alloc] initWithArray:filenames];
    desktopLaunchers = [launchers copy];
    isUpdate = toUpdate;
    isAnimate = isDrawAnimation;
  }

  return self;
}

- (void)dealloc
{
  [directoryPath release];
  [directoryContents release];
  [selectedFiles release];
  [desktopLaunchers release];
  [super dealloc];
}

- (void)_updateItems:(NSMutableArray *)items fileView:(WMIconView *)view
{
  NSArray *iconsCopy = [[view icons] copy];

  NSDebugLLog(@"IconViewer", @"_updateItems: %lu", [items count]);

  for (PathIcon *icon in iconsCopy) {
    NSString *filename = [[[icon paths] firstObject] lastPathComponent];
    if (![items containsObject:filename] || [desktopLaunchers objectForKey:filename]) {
      [view performSelectorOnMainThread:@selector(removeIcon:) withObject:icon waitUntilDone:YES];
    } else {
      [items removeObject:filename];
    }
  }
  [iconsCopy release];
}

- (void)main
{
  NSString *path;
  PathIcon *anIcon;
  NSUInteger x, y, slotsWide, slotsTallVisible;
  NSMutableSet *selectedIcons = [NSMutableSet new];
  NSMutableArray *iconsToAdd = [NSMutableArray new];

  if (isAnimate != NO) {
    [iconView performSelectorOnMainThread:@selector(drawOpenAnimation)
                               withObject:nil
                            waitUntilDone:NO];
  }

  NSDebugLLog(@"IconViewer", @"IconView: Begin path loading... %@ [%@]", directoryPath,
              selectedFiles);

  x = y = 0;
  slotsWide = [iconView slotsWide];
  slotsTallVisible = [iconView slotsTallVisible];

  if (isUpdate != NO) {
    [self _updateItems:directoryContents fileView:iconView];
  }

  selectedIcons = [NSMutableSet new];
  iconsToAdd = [NSMutableArray new];

  for (NSString *filename in directoryContents) {
    path = [directoryPath stringByAppendingPathComponent:filename];

    anIcon = [[PathIcon alloc] init];
    [anIcon setPaths:[NSArray arrayWithObject:path]];
    NSDictionary *launcher = [desktopLaunchers objectForKey:filename];
    [anIcon setLabelString:[launcher objectForKey:@"name"] ?: filename];
    [anIcon setIconImage:[launcher objectForKey:@"image"] ?: [[NSApp delegate] iconForFile:path]];

    [iconsToAdd addObject:anIcon];
    if ([selectedFiles containsObject:filename]) {
      [selectedIcons addObject:anIcon];
    }
    [anIcon release];

    x++;
    if (x == slotsWide) {
      y++;
      x = 0;
    }
    // Add icons on per page basis
    if (y == slotsTallVisible && [iconView isAnimating] == NO) {
      [iconView performSelectorOnMainThread:@selector(addIcons:)
                                 withObject:iconsToAdd
                              waitUntilDone:YES];
      [iconsToAdd removeAllObjects];
      x = y = 0;
    }
  }

  if ([iconsToAdd count] > 0) {
    [iconView performSelectorOnMainThread:@selector(addIcons:)
                               withObject:iconsToAdd
                            waitUntilDone:YES];
    [iconsToAdd removeAllObjects];
  }

  if ((isUpdate != NO) && selectedFiles && ([selectedFiles count] != [selectedIcons count])) {
    for (PathIcon *icon in [iconView icons]) {
      if ([selectedFiles containsObject:[[[icon paths] firstObject] lastPathComponent]]) {
        [selectedIcons addObject:icon];
      }
    }
  }
  [iconView performSelectorOnMainThread:@selector(selectIcons:)
                             withObject:selectedIcons
                          waitUntilDone:YES];

  NSDebugLLog(@"IconViewer", @"IconView: End path loading...");
  [selectedIcons release];
  [iconsToAdd release];

}

- (BOOL)isReady
{
  return YES;
}

@end

//=============================================================================
#pragma mark - WMIconView implementation
//=============================================================================
static NSRect boxRect;
static NSRect viewFrame;
@implementation WMIconView

- (id)validRequestorForSendType:(NSString *)st returnType:(NSString *)rt
{
  NSString *currentPath = [[[self delegate] selectedPaths] firstObject];

  if (currentPath && [st isEqual:NSStringPboardType])
    return self;
  else
    return nil;
}

- (BOOL)writeSelectionToPasteboard:(NSPasteboard *)pb types:(NSArray *)types
{
  NSString *currentPath = [[[self delegate] selectedPaths] firstObject];

  if (currentPath) {
    [pb declareTypes:[NSArray arrayWithObject:NSStringPboardType] owner:nil];
    [pb setString:currentPath forType:NSStringPboardType];
    return YES;
  } else {
    return NO;
  }
}

- (void)drawRect:(NSRect)r
{
  if (isDrawOpenAnimation) {
    NSFrameRect(boxRect);
  } else {
    [super drawRect:r];
  }
}
- (void)drawOpenAnimation
{
  NSUInteger step = 5;
  NSUInteger power = 1;

  isDrawOpenAnimation = YES;

  viewFrame = [self frame];
  // viewFrame = [[[self enclosingScrollView] contentView] frame];

  while (boxRect.size.width < viewFrame.size.width || boxRect.size.height < viewFrame.size.height) {
    boxRect.origin.x -= step * power;
    if (boxRect.origin.x < 0)
      boxRect.origin.x = 0;
    boxRect.origin.y -= step * power;
    if (boxRect.origin.y < 0)
      boxRect.origin.y = 0;

    boxRect.size.width += (step * power) * 2;
    if (boxRect.size.width > viewFrame.size.width)
      boxRect.size.width = viewFrame.size.width;
    boxRect.size.height += (step * power) * 2;
    if (boxRect.size.height > viewFrame.size.height)
      boxRect.size.height = viewFrame.size.height;
    power++;

    [self displayRect:NSMakeRect(boxRect.origin.x, boxRect.origin.y, boxRect.size.width, 1)];
    [self displayRect:NSMakeRect(boxRect.origin.x, boxRect.origin.y, 1, boxRect.size.height)];
    [self displayRect:NSMakeRect(boxRect.origin.x + boxRect.size.width - 1, boxRect.origin.y, 1,
                                 boxRect.size.height)];
    [self displayRect:NSMakeRect(boxRect.origin.x, boxRect.origin.y + boxRect.size.height - 1,
                                 boxRect.size.width, 1)];
  }

  isDrawOpenAnimation = NO;
  [self setNeedsDisplay:YES];
}
- (BOOL)isAnimating
{
  return isDrawOpenAnimation;
}
@end

//=============================================================================
#pragma mark - IconViewer implementation
//=============================================================================
@implementation IconViewer

- (void)dealloc
{
  NSDebugLLog(@"Memory", @"[IconViewer](%@) -dealloc", rootPath);
  [[NSNotificationCenter defaultCenter] removeObserver:self];

  if (itemsLoader != nil) {
    if ([itemsLoader isFinished] == NO) {
      [itemsLoader cancel];
    }
    [itemsLoader removeObserver:self forKeyPath:@"isFinished"];
    [itemsLoader release];
  }

  TEST_RELEASE(_owner);
  TEST_RELEASE(rootPath);
  TEST_RELEASE(currentPath);
  TEST_RELEASE(selection);

  TEST_RELEASE(view);

  NSDebugLLog(@"Memory", @"[IconViewer](%@) -dealloc - END", rootPath);
  [super dealloc];
}

- init
{
  NSUserDefaults *df = [NSUserDefaults standardUserDefaults];
  NSSize iconSize;

  [super init];

  // IconView
  iconView = [[WMIconView alloc] initSlotsWide:3];
  [iconView setDelegate:self];
  [iconView setTarget:self];
  [iconView setDragAction:@selector(iconDragged:withEvent:)];
  [iconView setAllowsAlphanumericSelection:YES];
  [iconView setSendsDoubleActionOnReturn:YES];
  [iconView setDoubleAction:@selector(open:)];
  [iconView setAutoAdjustsToFitIcons:YES];
  iconSize = [NXTIconView defaultSlotSize];
  if ([[OSEDefaults userDefaults] objectForKey:@"IconSlotWidth"]) {
    iconSize.width = [[OSEDefaults userDefaults] floatForKey:@"IconSlotWidth"];
    [iconView setSlotSize:iconSize];
  }
  [iconView registerForDraggedTypes:@[ NSFilenamesPboardType ]];

  // ScrollView
  view = [[NSScrollView alloc] initWithFrame:NSMakeRect(0, 0, 300, 300)];
  [view setBorderType:NSBezelBorder];
  [view setHasVerticalScroller:YES];
  [view setHasHorizontalScroller:NO];

  [view setDocumentView:iconView];
  [iconView setFrame:NSMakeRect(0, 0, [[view contentView] frame].size.width, 0)];
  [iconView setAutoresizingMask:(NSViewWidthSizable | NSViewHeightSizable)];

  // Operation
  operationQ = [[NSOperationQueue alloc] init];
  itemsLoader = nil;
  doAnimation = NO;

  [[NSNotificationCenter defaultCenter] addObserver:self
                                           selector:@selector(iconWidthDidChange:)
                                               name:@"IconSlotWidthDidChangeNotification"
                                             object:nil];

  currentPath = nil;
  selection = nil;
  rootPath = @"/";

  [iconView release];

  return self;
}

//=============================================================================
#pragma mark - Viewer protocol methods
//=============================================================================
+ (NSString *)viewerType
{
  return _(@"Icon");
}

+ (NSString *)viewerShortcut
{
  return _(@"I");
}

- (NSView *)view
{
  return view;
}

- (NSView *)keyView
{
  return iconView;
}

- (void)setOwner:(FileViewer *)owner
{
  ASSIGN(_owner, owner);
}

- (void)setRootPath:(NSString *)path
{
  ASSIGN(rootPath, path);
}
- (NSString *)fullPath
{
  return [rootPath stringByAppendingPathComponent:currentPath];
}

- (CGFloat)columnWidth
{
  return [[OSEDefaults userDefaults] floatForKey:@"IconSlotWidth"];
}
- (void)setColumnWidth:(CGFloat)width
{
  // Implement
}
- (NSUInteger)columnCount
{
  return 3;
}
- (void)setColumnCount:(NSUInteger)num
{
  //
}
- (NSInteger)numberOfEmptyColumns
{
  return 0;
}
- (void)setNumberOfEmptyColumns:(NSInteger)num
{
  // Do nothing: Viewer protocol method
}

- (NSArray *)selectedPaths
{
  NSMutableArray *pathList;
  NSString *pathPrefix;

  if (!currentPath)
    return nil;

  pathList = [NSMutableArray new];
  pathPrefix = [rootPath stringByAppendingPathComponent:currentPath];

  if (selection && [selection count] > 0) {
    for (NSString *path in selection) {
      path = [pathPrefix stringByAppendingPathComponent:path];
      [pathList addObject:path];
    }
    return pathList;
  } else {
    [pathList addObject:currentPath];
  }

  return pathList;
}

//=============================================================================
#pragma mark - Actions
//=============================================================================
- (void)displayPath:(NSString *)dirPath selection:(NSArray *)filenames
{
  NSArray *dirContents;
  NSString *path;

  if (!dirPath || [dirPath isEqualToString:@""])
    return;

  if ([currentPath isEqualToString:dirPath]) {
    updateOnDisplay = YES;
  }

  if (itemsLoader != nil && [itemsLoader isFinished] == NO) {
    [itemsLoader cancel];
  }

  if (updateOnDisplay == NO) {
    ASSIGN(currentPath, dirPath);
    [iconView removeAllIcons];
  }
  ASSIGN(selection, filenames);

  NSDebugLLog(@"IconViewer", @"[IconViewer(%@)]: display path: %@ updateOnDisplay:%i", rootPath,
              dirPath, updateOnDisplay);
  
  path = [rootPath stringByAppendingPathComponent:dirPath];
  dirContents = [_owner directoryContentsAtPath:dirPath forPath:nil];
  // GTK icon lookup belongs to Workspace's main thread.
  NSDictionary *launcherNames = [[NSApp delegate] desktopLauncherNamesInDirectory:path];
  NSMutableDictionary *launchers = [NSMutableDictionary dictionaryWithCapacity:[launcherNames count]];
  for (NSString *filename in launcherNames) {
    NSString *fullPath = [path stringByAppendingPathComponent:filename];
    NSImage *image = [[NSApp delegate] iconForFile:fullPath];
    [launchers setObject:@{@"name": [launcherNames objectForKey:filename], @"image": image}
                  forKey:filename];
  }

  itemsLoader = [[ViewerItemsLoader alloc] initWithIconView:iconView
                                                       path:path
                                                   contents:dirContents
                                                  selection:filenames
                                            desktopLaunchers:launchers
                                                     update:updateOnDisplay
                                                    animate:doAnimation];
  [itemsLoader addObserver:self forKeyPath:@"isFinished" options:0 context:self];
  [operationQ addOperation:itemsLoader];

  [_owner setWindowEdited:YES];
}
- (void)reloadPathWithSelection:(NSString *)relativePath
{
  NSRect r = [iconView visibleRect];

  [self displayPath:relativePath selection:selection];
  [iconView scrollRectToVisible:r];
}
- (void)reloadPath:(NSString *)reloadPath
{
  NSDebugLLog(@"IconViewer", @"[IconViewer] reloadPath: %@, currentPath: %@", reloadPath,
              currentPath);

  // If changes were occured up the `currentPath` it may be a result of:
  // 1. The contents of folder out of our focus was changed or,
  // 2. Selected folder was destroyed.
  // In the code below we're trying to check if (2) case has happened.
  if (([reloadPath isEqualToString:currentPath] == NO) &&
      ([[NSFileManager defaultManager] fileExistsAtPath:currentPath] == YES)) {
    return;
  }

  [self displayPath:reloadPath selection:selection];
}
- (void)open:sender
{
  NSSet *selected = [iconView selectedIcons];
  NSString *path, *fullPath;
  NSString *appName, *fileType;

  NSDebugLLog(@"IconViewer", @"[IconViewer] open path:%@ selection:%@", currentPath, selection);

  if ([selected count] == 0) {
    [_owner displayPath:currentPath selection:nil sender:self];
  } else if ([selected count] == 1) {
    path = [currentPath stringByAppendingPathComponent:[selection objectAtIndex:0]];
    fullPath = [rootPath stringByAppendingPathComponent:path];
    [(NSWorkspace *)[NSApp delegate] getInfoForFile:fullPath application:&appName type:&fileType];

    if ([fileType isEqualToString:NSDirectoryFileType] ||
        [fileType isEqualToString:NSFilesystemFileType]) {
      doAnimation = YES;
      boxRect = [[[iconView selectedIcons] anyObject] frame];
      [self displayPath:path selection:nil];
      [_owner displayPath:path selection:nil sender:self];
    } else {
      [_owner open:sender];
    }
  }
}

- (void)scrollToRange:(NSRange)range
{
  // Do nothing
}
- (BOOL)becomeFirstResponder
{
  return YES;
}

// --- Events
- (void)currentSelectionRenamedTo:(NSString *)newName
{
  PathIcon *icon = [[iconView selectedIcons] anyObject];
  NSString *path;

  if (icon) {
    [icon setLabelString:[newName lastPathComponent]];
    path = [rootPath stringByAppendingPathComponent:newName];
    [icon setIconImage:[[NSApp delegate] iconForFile:path]];
  } else {
    [self displayPath:newName selection:selection];
  }
}

// -- Notifications
- (void)iconWidthDidChange:(NSNotification *)notification
{
  OSEDefaults *df = [OSEDefaults userDefaults];
  NSSize slotSize = [iconView slotSize];

  slotSize.width = [df floatForKey:@"IconSlotWidth"];
  [iconView setSlotSize:slotSize];
}

// -- NSOperation
- (void)observeValueForKeyPath:(NSString *)keyPath
                      ofObject:(id)object
                        change:(NSDictionary *)change
                       context:(void *)context
{
  NXTIconLabel *iconLabel;

  NSDebugLLog(@"IconViewer", @"IconView: Observer `%@` of '%@' was called.", [self className],
              keyPath);
  for (PathIcon *icon in [iconView icons]) {
    BOOL launcher = [[NSApp delegate] desktopLauncherNameForPath:[[icon paths] firstObject]] != nil;
    [icon setEditable:!launcher];
    [icon setDelegate:self];
    [icon setTarget:self];
    [icon setDoubleAction:@selector(open:)];
    [icon setDragAction:@selector(iconDragged:withEvent:)];
    [icon registerForDraggedTypes:@[ NSFilenamesPboardType ]];
    iconLabel = [icon label];
    [iconLabel setNextKeyView:iconView];
    [iconLabel setIconLabelDelegate:_owner];
  }

  // [iconView scrollPoint:NSZeroPoint];
  [iconView performSelectorOnMainThread:@selector(adjustToFitIcons)
                             withObject:nil
                          waitUntilDone:YES];
  [[view window] makeFirstResponder:iconView];
  [_owner setWindowEdited:NO];
  updateOnDisplay = NO;
  doAnimation = NO;
}

//=============================================================================
#pragma mark - Local
//=============================================================================
//
// --- NXTIconView delegate
//
- (void)iconView:(NXTIconView *)anIconView didChangeSelectionTo:(NSSet *)selectedIcons
{
  NSMutableArray *selected = [NSMutableArray array];
  BOOL showsExpanded = ([selectedIcons count] == 1) ? YES : NO;

  if (anIconView != iconView)
    return;

  for (PathIcon *icon in selectedIcons) {
    [icon setShowsExpandedLabelWhenSelected:showsExpanded];
    [selected addObject:[[[icon paths] firstObject] lastPathComponent]];
  }

  NSDebugLLog(@"IconViewer", @"[IconViewer(%@)]: selection did change to: %@.", currentPath,
              selected);

  ASSIGN(selection, [selected copy]);

  [_owner displayPath:currentPath selection:selection sender:self];
}

- (void)keyDown:(NSEvent *)ev
{
  NSString *characters = [ev characters];
  NSUInteger charsLength = [characters length];
  unichar ch = 0;
  NSUInteger modifierFlags = [ev modifierFlags];

  if (charsLength > 0) {
    ch = [characters characterAtIndex:0];
  }

  NSDebugLLog(@"IconViewer", @"[IconViewer] keyDown: %c", ch);

  if ((ch == NSUpArrowFunctionKey) && (modifierFlags & NSCommandKeyMask)) {
    [self displayPath:[currentPath stringByDeletingLastPathComponent]
            selection:@[ [currentPath lastPathComponent] ]];
    return;
  } else if ((ch == NSDownArrowFunctionKey) && modifierFlags & NSCommandKeyMask) {
    [self open:nil];
    return;
  }

  /*
  if (allowsAlphanumericSelection && (ch < 0xF700) && (charsLength > 0))
    {
      NSMatrix *matrix;
      NSString *sv;
      NSInteger i, n, s;
      NSInteger match;
      NSInteger selectedColumn;
      SEL lcarcSel = @selector(loadedCellAtRow:column:);
      IMP lcarc = [self methodForSelector:lcarcSel];

      // NSDebugLLog(@"IconViewer", @"selectedColumn: %i", selectedColumn);

      matrix = [self matrixInColumn:selectedColumn];
      n = [matrix numberOfRows];
      s = [matrix selectedRow];

      if (clickTimer && [clickTimer isValid]) {
        [clickTimer invalidate];
      }
      clickTimer =
        [NSTimer
              scheduledTimerWithTimeInterval:0.8
                                      target:self
                                    selector:@selector(_performClick:)
                                    userInfo:matrix
                                     repeats:NO];
      if (!_charBuffer)
        {
          _charBuffer = [characters substringToIndex:1];
          RETAIN(_charBuffer);
        }
      else
        {
          if (([ev timestamp] - _lastKeyPressed < 2.0)
              && (_alphaNumericalLastColumn == selectedColumn)
              && s >= 0)
            {
              NSString *transition;
              transition = [_charBuffer
                                 stringByAppendingString:
                               [characters substringToIndex:1]];
              RELEASE(_charBuffer);
              _charBuffer = transition;
              RETAIN(_charBuffer);
            }
          else
            {
              RELEASE(_charBuffer);
              _charBuffer = [characters substringToIndex:1];
              RETAIN(_charBuffer);
            }
        }

      // NSDebugLLog(@"BrowserViewer", @"_charBuffer: %@ _lastKeyPressed:%f(%f) selected:%i",
      //       _charBuffer, _lastKeyPressed, [ev timestamp], s);

      _alphaNumericalLastColumn = selectedColumn;
      _lastKeyPressed = [ev timestamp];

      //[[self loadedCellAtRow:column:] stringValue]
      sv = [((*lcarc)(self, lcarcSel, s, selectedColumn)) stringValue];

      // selected cell aleady contains typed string - _charBuffer
      if (([sv length] > 0) && ([sv hasPrefix:_charBuffer]))
        {
          return;
        }

      // search row from selected to the bottom
      match = -1;
      for (i = s + 1; i < n; i++)
        {
          sv = [((*lcarc)(self, lcarcSel, i, selectedColumn)) stringValue];
          if (([sv length] > 0) && ([sv hasPrefix: _charBuffer]))
            {
              match = i;
              break;
            }
        }
      // previous search found nothing, start from top
      if (i == n)
        {
          for (i = 0; i < s; i++)
            {
              sv = [((*lcarc)(self, lcarcSel, i, selectedColumn))
                     stringValue];
              if (([sv length] > 0)
                  && ([sv hasPrefix: _charBuffer]))
                {
                  match = i;
                  break;
                }
            }
        }
      if (match != -1)
        {
          [matrix deselectAllCells];
          [matrix selectCellAtRow:match column:0];
          [matrix scrollCellToVisibleAtRow:match column:0];
          // click performed with timer
          // [matrix performClick:self];
          return;
        }

      _lastKeyPressed = 0.;
      return;
    }
  */
}

//=============================================================================
#pragma mark - Drag and Drop
//=============================================================================
// NXTIconView delegate
- (void)iconDragged:(PathIcon *)sender withEvent:(NSEvent *)ev
{
  NSArray *paths;
  NSPasteboard *pb = [NSPasteboard pasteboardWithName:NSDragPboard];
  NSRect iconFrame = [sender frame];
  NSPoint iconLocation;
  PathIcon *icon = [[iconView icons] lastObject];

  _dragSource = self;
  _dragIcon = sender;

  iconLocation.x = iconFrame.origin.x + 8;
  iconLocation.y = iconFrame.origin.y + (iconFrame.size.width - 16);

  [_dragIcon setSelected:NO];
  [_dragIcon setDimmed:YES];

  paths = [_dragIcon paths];
  _dragMask = [_owner draggingSourceOperationMaskForPaths:paths];

  [pb declareTypes:@[ NSFilenamesPboardType ] owner:nil];
  [pb setPropertyList:paths forType:NSFilenamesPboardType];

  [iconView dragImage:[_dragIcon iconImage]
                   at:iconLocation
               offset:NSZeroSize
                event:ev
           pasteboard:pb
               source:_dragSource
            slideBack:YES];
}

// NSDraggingSource
- (NSDragOperation)draggingSourceOperationMaskForLocal:(BOOL)isLocal
{
  return _dragMask;
}

- (void)draggedImage:(NSImage *)image endedAt:(NSPoint)screenPoint deposited:(BOOL)didDeposit
{
  [_dragIcon setSelected:YES];
  [_dragIcon setDimmed:NO];
}

@end
