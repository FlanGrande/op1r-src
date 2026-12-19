"""Reject numeric attributes R246 cannot parse, including the SVG in a built plugin."""
from pathlib import Path
import re
import struct
import sys
import xml.etree.ElementTree as ET


def check(svg, label):
    root = ET.fromstring(svg)
    groups = [node.get('id') for node in root if node.tag.endswith('}g')]
    if groups != ['day', 'valley', 'green_bank', 'grass', 'red_bank', 'rest_creeper', 'rock']:
        raise SystemExit(f'{label}: unexpected cache prefix order: {groups}')
    for element in root.iter():
        tag = element.tag.split('}')[-1]
        if tag not in ('rect', 'line'):
            continue
        for name, value in element.attrib.items():
            if name in ('x', 'y', 'width', 'height', 'x1', 'y1', 'x2', 'y2', 'stroke-width'):
                if not re.fullmatch(r'-?[0-9]+(?:\.[0-9]{1,4})?', value):
                    raise SystemExit(f'{label}: {tag} {name}="{value}": R246 requires plain numbers with at most four decimal places')


if __name__ == '__main__':
    source = Path(__file__).resolve().parents[1] / 'sinecraft.svg'
    svg = source.read_bytes()
    check(svg, source)
    for path in sys.argv[1:]:
        plugin = Path(path).read_bytes()
        magic, offset, size, _ = struct.unpack_from('<4I', plugin, len(plugin) - 16)
        if magic != 0x5431504F or offset + size != len(plugin) - 16:
            raise SystemExit(f'{path}: invalid OP1P trailer')
        embedded = plugin[:offset].rstrip(b'\0')
        check(embedded, path)
        if embedded != svg:
            raise SystemExit(f'{path}: packaged SVG differs from {source}')
    print('Sinecraft SVG: R246 numeric format OK')
