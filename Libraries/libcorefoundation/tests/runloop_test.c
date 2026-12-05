// cc test.c -framework CoreFoundation -O

#include <CoreFoundation/CoreFoundation.h>
#include <CoreFoundation/CFFileDescriptor.h>
#include <CoreFoundation/CFLogUtilities.h>

#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <X11/Xlib.h>

static int CantManageScreen = 0;
static int _wmRunningErrorHandler(Display *dpy, XErrorEvent *error)
{
  CantManageScreen = 1;
  return -1;
}

static Display *xDisplay = NULL;
static long event_mask;
static int xScreen = -1;

static void fdCallBack(CFFileDescriptorRef fdref, CFOptionFlags callBackTypes, void *info)
{
  int fd = CFFileDescriptorGetNativeDescriptor(fdref);
  XEvent event;

  printf("callout on descriptor '%i'\n", fd);

  while (XPending(xDisplay) > 0) {
    XNextEvent(xDisplay, &event);
  }

  CFFileDescriptorEnableCallBacks(fdref, kCFFileDescriptorReadCallBack);
}

static Bool startWindowManager(void)
{
  XErrorHandler oldHandler;

  oldHandler = XSetErrorHandler((XErrorHandler)_wmRunningErrorHandler);
  event_mask = SubstructureRedirectMask;

  xDisplay = XOpenDisplay(NULL);
  xScreen = DefaultScreen(xDisplay);
  XSelectInput(xDisplay, RootWindow(xDisplay, xScreen), event_mask);

  XSync(xDisplay, False);
  XSetErrorHandler(oldHandler);

  if (CantManageScreen) {
    CFLog(kCFLogLevelError, CFSTR("%s: Can't open display"), __func__);
    return False;
  } else {
    return True;
  }
}

static void stopWindowManager(void)
{
  event_mask &= ~(SubstructureRedirectMask);
  XSelectInput(xDisplay, RootWindow(xDisplay, xScreen), event_mask);
  XSync(xDisplay, False);
  XCloseDisplay(xDisplay);
}

int main(int argc, char *argv[])
{
  CFFileDescriptorRef fdRef;
  CFRunLoopSourceRef rlSource;
  int fd;

  if (argc < 2) {
    char *display_name = getenv("DISPLAY");
    if (display_name == NULL) {

    }
    if (startWindowManager() == False) {
      return 1;
    }
    fd = ConnectionNumber(xDisplay);
  } else {
    fd = open(argv[1], O_RDONLY);
  }

  fprintf(stderr, "= START: runloop setup: %p (main: %p) FD: %i\n", CFRunLoopGetCurrent(),
          CFRunLoopGetMain(), fd);

  // File descriptor
  fdRef = CFFileDescriptorCreate(kCFAllocatorDefault, fd, true, fdCallBack, NULL);
  CFFileDescriptorEnableCallBacks(fdRef, kCFFileDescriptorReadCallBack);
  // Runloop
  rlSource = CFFileDescriptorCreateRunLoopSource(kCFAllocatorDefault, fdRef, 0);
  CFRunLoopAddSource(CFRunLoopGetCurrent(), rlSource, kCFRunLoopDefaultMode);
  CFRelease(rlSource);

  fprintf(stderr, "= FINISH: runloop setup: %p (main: %p)\n", CFRunLoopGetCurrent(),
          CFRunLoopGetMain());

  CFRunLoopRun();
  stopWindowManager();

  return 0;
}
