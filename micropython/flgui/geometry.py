"""
tkpher geometry managers - pack, grid, place
"""

class GeometryError(Exception):
    pass

def pack(*widgets, **options):
    """Pack widget(s) using tkinter pack geometry manager"""
    side = options.get('side', 'top')
    fill = options.get('fill', 'none')
    expand = options.get('expand', False)
    padx = options.get('padx', 0)
    pady = options.get('pady', 0)
    anchor = options.get('anchor', 'center')

    for widget in widgets:
        widget._pack_side = side
        widget._pack_fill = fill
        widget._pack_expand = expand
        widget._pack_padx = padx
        widget._pack_pady = pady
        widget._pack_anchor = anchor
        widget._packed = True

def grid(*widgets, **options):
    """Pack widget(s) using tkinter grid geometry manager"""
    row = options.get('row', None)
    column = options.get('column', None)
    rowspan = options.get('rowspan', 1)
    columnspan = options.get('columnspan', 1)
    sticky = options.get('sticky', '')
    padx = options.get('padx', 0)
    pady = options.get('pady', 0)
    ipadx = options.get('ipadx', 0)
    ipady = options.get('ipady', 0)

    current_row = 0
    for widget in widgets:
        if row is None:
            row = current_row

        widget._grid_row = row
        widget._grid_column = column if column is not None else 0
        widget._grid_rowspan = rowspan
        widget._grid_columnspan = columnspan
        widget._grid_sticky = sticky
        widget._grid_padx = padx
        widget._grid_pady = pady
        widget._grid_ipadx = ipadx
        widget._grid_ipady = ipady
        widget._gridded = True
        current_row += 1

def place(*widgets, **options):
    """Pack widget(s) using tkinter place geometry manager"""
    x = options.get('x', 0)
    y = options.get('y', 0)
    width = options.get('width', None)
    height = options.get('height', None)
    relx = options.get('relx', None)
    rely = options.get('rely', None)
    relwidth = options.get('relwidth', None)
    relheight = options.get('relheight', None)
    anchor = options.get('anchor', 'nw')

    for widget in widgets:
        widget._place_x = x
        widget._place_y = y
        widget._place_width = width
        widget._place_height = height
        widget._place_relx = relx
        widget._place_rely = rely
        widget._place_relwidth = relwidth
        widget._place_relheight = relheight
        widget._place_anchor = anchor
        widget._placed = True

def grid_configure(widget, **options):
    """Configure grid options for a widget"""
    if 'row' in options:
        widget._grid_row = options['row']
    if 'column' in options:
        widget._grid_column = options['column']
    if 'rowspan' in options:
        widget._grid_rowspan = options['rowspan']
    if 'columnspan' in options:
        widget._grid_columnspan = options['columnspan']
    if 'sticky' in options:
        widget._grid_sticky = options['sticky']
    if 'padx' in options:
        widget._grid_padx = options['padx']
    if 'pady' in options:
        widget._grid_pady = options['pady']

def pack_configure(widget, **options):
    """Configure pack options for a widget"""
    if 'side' in options:
        widget._pack_side = options['side']
    if 'fill' in options:
        widget._pack_fill = options['fill']
    if 'expand' in options:
        widget._pack_expand = options['expand']
    if 'padx' in options:
        widget._pack_padx = options['padx']
    if 'pady' in options:
        widget._pack_pady = options['pady']
    if 'anchor' in options:
        widget._pack_anchor = options['anchor']

def place_configure(widget, **options):
    """Configure place options for a widget"""
    if 'x' in options:
        widget._place_x = options['x']
    if 'y' in options:
        widget._place_y = options['y']
    if 'width' in options:
        widget._place_width = options['width']
    if 'height' in options:
        widget._place_height = options['height']
    if 'relx' in options:
        widget._place_relx = options['relx']
    if 'rely' in options:
        widget._place_rely = options['rely']
    if 'relwidth' in options:
        widget._place_relwidth = options['relwidth']
    if 'relheight' in options:
        widget._place_relheight = options['relheight']
    if 'anchor' in options:
        widget._place_anchor = options['anchor']

class PackManager:
    """Simple pack manager implementation"""

    def __init__(self):
        self._widgets = []

    def add(self, widget, **options):
        widget._pack_options = {
            'side': options.get('side', 'top'),
            'fill': options.get('fill', 'none'),
            'expand': options.get('expand', False),
            'padx': options.get('padx', 0),
            'pady': options.get('pady', 0),
            'anchor': options.get('anchor', 'center'),
        }
        self._widgets.append(widget)

class GridManager:
    """Simple grid manager implementation"""

    def __init__(self, rows=10, columns=10):
        self._rows = rows
        self._columns = columns
        self._grid = [[None] * columns for _ in range(rows)]
        self._used_rows = set()
        self._used_cols = set()

    def add(self, widget, row=None, column=None, **options):
        if row is None:
            row = max(self._used_rows, default=0) + 1
        if column is None:
            column = 0

        widget._grid_row = row
        widget._grid_column = column
        widget._grid_rowspan = options.get('rowspan', 1)
        widget._grid_columnspan = options.get('columnspan', 1)
        widget._grid_sticky = options.get('sticky', '')