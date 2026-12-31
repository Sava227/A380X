"""Make the ATC mailbox on the lower ECAM screen touchable: one invisible quad over the screen's lower quarter.

Only a380x_cockpit_controls.obj changes; the visible screen quad stays as it is. Same plane and UV mapping as the
visible quad (sd_cockpit_device.augment_screen), 1 mm in front of it. Running it again changes nothing. It keeps no copy:
save the object first, putting it back is the undo.

    python3 tools/sd_mailbox_touch.py <aircraft folder>
"""
import sys
from pathlib import Path

from avionics_panel_layout import SD_SCREEN_SURFACE
from build_cockpit_controls import mfd_surface_normal
from obj8_numbers import fmt as obj8_fmt  # X-Plane cannot read exponent notation
from sd_cockpit_device import SD_CHANNEL, SD_DEVICE, append_geometry

MARKER = '# A380X ATC MAILBOX TOUCH V1'
TOP = .25          # canvas y 768..1024 of 1024: v 0..0.25
LIFT = .003        # the visible quad is at .002
CONTROLS = 'objects/interior/cockpit-controls/a380x_cockpit_controls.obj'


def corners():
    """Bottom-left, top-left, top-right, bottom-right as seen from the seats, with their UVs."""
    x0, x1, y0, z0, y1, z1 = SD_SCREEN_SURFACE
    whole = ((x1, y0, z0), (x1, y1, z1), (x0, y1, z1), (x0, y0, z0))
    normal = mfd_surface_normal(whole)
    y, z = y0 + (y1 - y0) * TOP, z0 + (z1 - z0) * TOP
    part = ((x1, y0, z0), (x1, y, z), (x0, y, z), (x0, y0, z0))
    return normal, part, ((0, 0), (0, TOP), (1, TOP), (1, 0))


def augment(text):
    if MARKER in text:
        return text
    normal, part, uvs = corners()
    vertices = ['VT\t' + '\t'.join(obj8_fmt(n) for n in (*(p[i] + normal[i] * LIFT for i in range(3)), *normal, *uv))
                for p, uv in zip(part, uvs)]
    return append_geometry(text, vertices, [0, 1, 2, 0, 2, 3], [
        'ATTR_manip_none', 'ATTR_no_cockpit', 'ATTR_poly_os\t2', 'ATTR_draw_disable',
        f'ATTR_cockpit_device\t{SD_DEVICE}\t1\t{SD_CHANNEL}\t1',
        f'ATTR_manip_device\tarrow\t{SD_DEVICE}\tATC mailbox',
        'TRIS\t0\t6',
        'ATTR_manip_none', 'ATTR_no_cockpit', 'ATTR_draw_enable', 'ATTR_poly_os\t0'], MARKER)


if __name__ == '__main__':
    path = Path(sys.argv[1]) / CONTROLS
    old = path.read_bytes().decode('utf-8')
    new = augment(old.replace('\r\n', '\n'))
    if new == old:
        print('already there')
    else:
        temporary = path.with_name(path.name + '.new')
        temporary.write_bytes(new.encode('utf-8'))
        temporary.replace(path)
        print('ATC mailbox touch area added')
