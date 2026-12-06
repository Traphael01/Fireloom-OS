"""
tkpher event handling
"""

class Event:
    """Represents a GUI event"""
    def __init__(self, type=None, **kwargs):
        self.type = type
        self.x = kwargs.get('x', 0)
        self.y = kwargs.get('y', 0)
        self.keycode = kwargs.get('keycode', 0)
        self.keysym = kwargs.get('keysym', '')
        self.char = kwargs.get('char', '')
        self.widget = kwargs.get('widget', None)
        self.serial = kwargs.get('serial', 0)
        self.time = kwargs.get('time', 0)
        self.state = kwargs.get('state', 0)

    def __repr__(self):
        return f"Event(type={self.type}, x={self.x}, y={self.y})"

_event_queue = []

def bind(widget, sequence, func):
    """Bind an event to a widget"""
    if not hasattr(widget, '_event_bindings'):
        widget._event_bindings = {}
    widget._event_bindings[sequence] = func

def unbind(widget, sequence):
    """Unbind an event from a widget"""
    if hasattr(widget, '_event_bindings') and sequence in widget._event_bindings:
        del widget._event_bindings[sequence]

def mainloop(widget=None):
    """Main event loop. If widget is provided, run that widget's mainloop."""
    if widget:
        return widget.mainloop()

def _post_event(widget, event_type, **kwargs):
    """Post an event to the event queue"""
    event = Event(type=event_type, widget=widget, **kwargs)
    _event_queue.append(event)

def _process_events():
    """Process pending events"""
    while _event_queue:
        event = _event_queue.pop(0)
        _dispatch_event(event)

def _dispatch_event(event):
    """Dispatch an event to the appropriate handler"""
    if event.widget and hasattr(event.widget, '_event_bindings'):
        sequence = event.type
        if sequence in event.widget._event_bindings:
            event.widget._event_bindings[sequence](event)

class EventQueue:
    """Simple event queue"""

    def __init__(self):
        self._queue = []

    def put(self, event):
        self._queue.append(event)

    def get(self, block=True, timeout=None):
        while not self._queue:
            if not block:
                return None
        return self._queue.pop(0)

    def clear(self):
        self._queue = []

# Common event sequences
EVENT_BUTTON_PRESS = '<Button-1>'
EVENT_BUTTON_RELEASE = '<ButtonRelease-1>'
EVENT_DOUBLE_BUTTON = '<Double-Button-1>'
EVENT_KEY_PRESS = '<KeyPress>'
EVENT_KEY_RELEASE = '<KeyRelease>'
EVENT_ENTER = '<Enter>'
EVENT_LEAVE = '<Leave>'
EVENT_FOCUS_IN = '<FocusIn>'
EVENT_FOCUS_OUT = '<FocusOut>'
EVENT_MOTION = '<Motion>'
EVENT_CONFIGURE = '<Configure>'
EVENT_DESTROY = '<Destroy>'
EVENT_EXPOSE = '<Expose>'
EVENT_MAP = '<Map>'
EVENT_UNMAP = '<Unmap>'

# Modifier masks
EVENT_SHIFT = 1
EVENT_CONTROL = 4
EVENT_ALT = 8
EVENT_BUTTON1 = 256
EVENT_BUTTON2 = 512
EVENT_BUTTON3 = 1024
EVENT_BUTTON4 = 2048
EVENT_BUTTON5 = 4096