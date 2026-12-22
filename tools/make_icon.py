"""Draws packaging/icheiptv.png and .ico. Needs PySide6."""
import struct
import sys
from pathlib import Path

from PySide6.QtCore import QBuffer, QPointF, QRectF, Qt
from PySide6.QtGui import QColor, QGuiApplication, QImage, QLinearGradient, QPainter, QPen, QPolygonF

app = QGuiApplication(sys.argv + ["-platform", "offscreen"])
out = Path(__file__).resolve().parent.parent / "packaging"


def draw(size):
    img = QImage(size, size, QImage.Format_ARGB32_Premultiplied)
    img.fill(Qt.transparent)
    p = QPainter(img)
    p.setRenderHint(QPainter.Antialiasing)
    p.scale(size / 256, size / 256)
    pen = QPen(QColor("#dfe9f3"), 14, Qt.SolidLine, Qt.RoundCap)
    p.setPen(pen)
    p.drawLine(QPointF(128, 70), QPointF(82, 24))
    p.drawLine(QPointF(128, 70), QPointF(174, 24))
    grad = QLinearGradient(0, 60, 0, 236)
    grad.setColorAt(0, QColor("#3aa6f2"))
    grad.setColorAt(1, QColor("#1b5fa8"))
    p.setPen(Qt.NoPen)
    p.setBrush(grad)
    p.drawRoundedRect(QRectF(16, 62, 224, 170), 34, 34)
    p.setBrush(QColor("white"))
    p.drawPolygon(QPolygonF([QPointF(102, 102), QPointF(102, 192), QPointF(176, 147)]))
    p.end()
    return img


def png(img):
    buf = QBuffer()
    buf.open(QBuffer.WriteOnly)
    img.save(buf, "PNG")
    return bytes(buf.data())


draw(256).save(str(out / "icheiptv.png"))
images = [(s, png(draw(s))) for s in (16, 24, 32, 48, 256)]
head, body, offset = struct.pack("<HHH", 0, 1, len(images)), b"", 6 + 16 * len(images)
for s, data in images:
    head += struct.pack("<BBBBHHII", s % 256, s % 256, 0, 0, 1, 32, len(data), offset + len(body))
    body += data
(out / "icheiptv.ico").write_bytes(head + body)
