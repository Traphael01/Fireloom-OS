"""
FireLoom Graphics Library for CPython
Provides simple 2D graphics primitives for framebuffer drawing
"""

import ctypes
from typing import Tuple, Optional

# ANSI Color Codes
class Colors:
    BLACK = 0x000000
    DARK_GRAY = 0x333333
    RED = 0xFF0000
    GREEN = 0x00FF00
    BLUE = 0x0000FF
    CYAN = 0x00FFFF
    MAGENTA = 0xFF00FF
    YELLOW = 0xFFFF00
    LIGHT_GRAY = 0xCCCCCC
    WHITE = 0xFFFFFF
    
    # Extended palette
    DARK_RED = 0x800000
    DARK_GREEN = 0x008000
    DARK_BLUE = 0x000080
    ORANGE = 0xFFA500
    PINK = 0xFFB6C1
    PURPLE = 0x800080
    BROWN = 0xA52A2A


class Point:
    """2D point"""
    def __init__(self, x: int, y: int):
        self.x = x
        self.y = y
    
    def __repr__(self):
        return f"Point({self.x}, {self.y})"
    
    def distance_to(self, other: 'Point') -> float:
        """Euclidean distance"""
        dx = self.x - other.x
        dy = self.y - other.y
        return (dx*dx + dy*dy) ** 0.5


class Rect:
    """Rectangle defined by top-left corner, width, height"""
    def __init__(self, x: int, y: int, w: int, h: int):
        self.x = x
        self.y = y
        self.w = w
        self.h = h
    
    @property
    def x2(self) -> int:
        return self.x + self.w
    
    @property
    def y2(self) -> int:
        return self.y + self.h
    
    def contains(self, p: Point) -> bool:
        """Check if point is inside rectangle"""
        return self.x <= p.x < self.x2 and self.y <= p.y < self.y2
    
    def intersects(self, other: 'Rect') -> bool:
        """Check if two rectangles intersect"""
        return not (self.x2 <= other.x or other.x2 <= self.x or
                   self.y2 <= other.y or other.y2 <= self.y)
    
    def __repr__(self):
        return f"Rect({self.x}, {self.y}, {self.w}, {self.h})"


class Canvas:
    """
    Drawing surface with framebuffer interface
    Assumes 32-bit RGBA framebuffer (little-endian: BGRA)
    """
    
    def __init__(self, width: int, height: int, fb_addr: Optional[int] = None):
        self.width = width
        self.height = height
        self.fb_addr = fb_addr
        
        # Local buffer if no framebuffer address provided
        if fb_addr is None:
            self.buffer = bytearray(width * height * 4)
            self.fb_addr = id(self.buffer)
        else:
            self.buffer = None
    
    def _clip_line(self, x1: int, y1: int, x2: int, y2: int) -> Optional[Tuple]:
        """Cohen-Sutherland line clipping"""
        def _encode(x, y):
            code = 0
            if x < 0: code |= 1
            elif x >= self.width: code |= 2
            if y < 0: code |= 4
            elif y >= self.height: code |= 8
            return code
        
        while True:
            c1 = _encode(x1, y1)
            c2 = _encode(x2, y2)
            
            if (c1 | c2) == 0:
                return (x1, y1, x2, y2)
            if (c1 & c2) != 0:
                return None
            
            c = c1 if c1 != 0 else c2
            
            if c & 1:
                x = 0
                y = y1 + (y2 - y1) * (x - x1) // (x2 - x1)
            elif c & 2:
                x = self.width - 1
                y = y1 + (y2 - y1) * (x - x1) // (x2 - x1)
            elif c & 4:
                y = 0
                x = x1 + (x2 - x1) * (y - y1) // (y2 - y1)
            else:
                y = self.height - 1
                x = x1 + (x2 - x1) * (y - y1) // (y2 - y1)
            
            if c == c1:
                x1, y1 = x, y
            else:
                x2, y2 = x, y
    
    def pixel(self, x: int, y: int, color: int = Colors.WHITE) -> None:
        """Set a single pixel"""
        if 0 <= x < self.width and 0 <= y < self.height:
            offset = (y * self.width + x) * 4
            # Convert RGB to BGRA (little-endian framebuffer)
            b = (color >> 0) & 0xFF
            g = (color >> 8) & 0xFF
            r = (color >> 16) & 0xFF
            pixel_data = bytes([b, g, r, 0xFF])
            
            if self.buffer is not None:
                self.buffer[offset:offset+4] = pixel_data
    
    def line(self, x1: int, y1: int, x2: int, y2: int, color: int = Colors.WHITE) -> None:
        """Draw line using Bresenham algorithm"""
        clipped = self._clip_line(x1, y1, x2, y2)
        if clipped is None:
            return
        x1, y1, x2, y2 = clipped
        
        dx = abs(x2 - x1)
        dy = abs(y2 - y1)
        sx = 1 if x2 > x1 else -1
        sy = 1 if y2 > y1 else -1
        err = dx - dy
        
        x, y = x1, y1
        while True:
            self.pixel(x, y, color)
            if x == x2 and y == y2:
                break
            e2 = 2 * err
            if e2 > -dy:
                err -= dy
                x += sx
            if e2 < dx:
                err += dx
                y += sy
    
    def rect(self, x: int, y: int, w: int, h: int, color: int = Colors.WHITE, 
             filled: bool = False) -> None:
        """Draw rectangle (outline or filled)"""
        if filled:
            for yy in range(y, y + h):
                self.line(x, yy, x + w - 1, yy, color)
        else:
            self.line(x, y, x + w - 1, y, color)
            self.line(x + w - 1, y, x + w - 1, y + h - 1, color)
            self.line(x + w - 1, y + h - 1, x, y + h - 1, color)
            self.line(x, y + h - 1, x, y, color)
    
    def circle(self, cx: int, cy: int, r: int, color: int = Colors.WHITE,
               filled: bool = False) -> None:
        """Draw circle using midpoint algorithm"""
        x = r
        y = 0
        d = 3 - 2 * r
        
        while x >= y:
            if filled:
                self.line(cx - x, cy + y, cx + x, cy + y, color)
                self.line(cx - x, cy - y, cx + x, cy - y, color)
                self.line(cx - y, cy + x, cx + y, cy + x, color)
                self.line(cx - y, cy - x, cx + y, cy - x, color)
            else:
                for px, py in [(cx + x, cy + y), (cx - x, cy + y),
                              (cx + x, cy - y), (cx - x, cy - y),
                              (cx + y, cy + x), (cx - y, cy + x),
                              (cx + y, cy - x), (cx - y, cy - x)]:
                    self.pixel(px, py, color)
            
            if d < 0:
                d = d + 4 * y + 6
            else:
                d = d + 4 * (y - x) + 10
                x -= 1
            y += 1
    
    def clear(self, color: int = Colors.BLACK) -> None:
        """Clear entire canvas with color"""
        self.rect(0, 0, self.width, self.height, color, filled=True)
    
    def fill_rect(self, rect: Rect, color: int = Colors.WHITE) -> None:
        """Fill a rectangle region"""
        self.rect(rect.x, rect.y, rect.w, rect.h, color, filled=True)
    
    def text(self, x: int, y: int, text: str, color: int = Colors.WHITE,
             bg_color: Optional[int] = None, scale: int = 1) -> None:
        """
        Simple text rendering using 5x7 bitmap font
        (placeholder - actual implementation requires font data)
        """
        # Basic ASCII rendering stub
        for i, char in enumerate(text):
            char_x = x + i * (5 * scale + 1)
            if char_x >= self.width:
                break
            # Placeholder: just draw a small rectangle for each char
            self.rect(char_x, y, 5 * scale, 7 * scale, color, filled=False)
    
    def get_pixel(self, x: int, y: int) -> int:
        """Read pixel color"""
        if not (0 <= x < self.width and 0 <= y < self.height):
            return 0
        
        offset = (y * self.width + x) * 4
        if self.buffer is not None:
            b, g, r, a = self.buffer[offset:offset+4]
            return (r << 16) | (g << 8) | b
        return 0
    
    def flush(self) -> None:
        """Flush buffer to framebuffer (if using local buffer)"""
        if self.buffer and self.fb_addr:
            dest = ctypes.cast(self.fb_addr, ctypes.POINTER(ctypes.c_byte * len(self.buffer)))
            dest[0][:] = self.buffer


# Convenence factory functions
def create_canvas(width: int = 1024, height: int = 768) -> Canvas:
    """Create a new canvas"""
    return Canvas(width, height)


def example_drawing():
    """Example: create and draw on canvas"""
    canvas = Canvas(800, 600)
    
    # Clear with black
    canvas.clear(Colors.BLACK)
    
    # Draw some shapes
    canvas.rect(50, 50, 700, 500, Colors.WHITE, filled=False)
    canvas.rect(100, 100, 600, 400, Colors.CYAN, filled=False)
    
    canvas.circle(400, 300, 100, Colors.RED, filled=False)
    canvas.circle(400, 300, 80, Colors.GREEN, filled=True)
    
    canvas.line(50, 50, 750, 550, Colors.YELLOW)
    canvas.line(750, 50, 50, 550, Colors.MAGENTA)
    
    return canvas


if __name__ == "__main__":
    print("FireLoom Graphics Library")
    print("Available: Canvas, Point, Rect, Colors")
    print("Example: canvas = create_canvas(800, 600)")
