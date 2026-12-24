#!/usr/bin/env python3
"""
Host-side tests for features.py: the settings read from compiled forms.
The forms are IFR built here byte by byte, shaped like RK3576DxeHii.vfr
(efivarstores with no question) and BootSettingsVfr.vfr (questions on a
buffer that stands for those variables).

    python3 scripts/test_features.py
"""
import importlib.util
import os
import struct
import unittest
import uuid
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location("features", os.path.join(HERE, "features.py"))
features = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(features)

RK3576DXE = '8b4f2e3d-ac5e-4f9b-c2d6-3e7e9f1b4d8c'
BOOT_SETTINGS = '10db9f57-b3c7-4bc0-985e-ddf1c7d92194'
NV_BS_RT = 7


def op(code, body, scope=False):
    return bytes([code, (len(body) + 2) | (0x80 if scope else 0)]) + body


END = op(0x29, b'')


def guid(s):
    return uuid.UUID(s).bytes_le


def formset(g, title, classes):
    return op(0x0E, guid(g) + struct.pack('<HHB', title, 0, len(classes)) + b''.join(guid(c) for c in classes), True)


def efivarstore(vid, name, size=1):
    return op(0x26, struct.pack('<H', vid) + guid(RK3576DXE) + struct.pack('<IH', NV_BS_RT, size) + name.encode() + b'\0')


def question(code, prompt, qid, vid, offset, rng, body=b''):
    return op(code, struct.pack('<HHHHHBB', prompt, 0, qid, vid, offset, 0, 0) + bytes(rng), True) + body + END


def option(sid, value):
    return op(0x09, struct.pack('<HBBB', sid, 0, 0, value))


def default(value):
    return op(0x5B, struct.pack('<HBB', 0, 0, value))


def rk3576dxe_ifr():
    return (formset(RK3576DXE, 1, [features.PLATFORM_SETUP_CLASS])
            + efivarstore(1, 'DefaultBootOs') + efivarstore(2, 'OsPickerTimeout') + efivarstore(3, 'BootStyle')
            + efivarstore(4, 'StartLast')
            + op(0x01, struct.pack('<HH', 1, 1), True) + END + END)


def boot_settings_ifr():
    style = question(0x05, 11, 0x10, 0x1000, 2, (0, 0, 0),
                     option(12, 0) + option(13, 1) + default(0))
    grayout = op(0x19, b'', True) + op(0x12, struct.pack('<HH', 0x10, 1))
    last = question(0x05, 15, 0x12, 0x1000, 4, (0, 0, 0), option(16, 0) + option(17, 1) + default(0))
    timeout = question(0x07, 14, 0x11, 0x1000, 3, (1, 30, 1), default(3))
    return (formset(BOOT_SETTINGS, 10, [features.FRONT_PAGE_CLASS])
            + op(0x24, guid(BOOT_SETTINGS) + struct.pack('<HH', 0x1000, 5) + b'BootSettings\0')
            + op(0x01, struct.pack('<HH', 1, 10), True)
            + style + last + grayout + timeout + END   # grayoutif
            + END + END)


STRINGS = {'en-US': {1: 'RK3576 Platform Configuration', 10: 'Boot Settings', 11: 'Boot Style',
                     12: 'Quick start (system picker)', 13: 'Normal boot', 14: 'OS Selection Timeout',
                     15: 'Start Last System Again', 16: 'Off', 17: 'On'}}


def settings(pcds):
    compiled = [('SystemPickerLib', boot_settings_ifr(), features.decode_ifr(boot_settings_ifr(), STRINGS, 'SystemPickerLib')),
                ('RK3576Dxe', rk3576dxe_ifr(), features.decode_ifr(rk3576dxe_ifr(), STRINGS, 'RK3576Dxe'))]
    return features.forms_settings(compiled, pcds)


class BootSettingsVariables(unittest.TestCase):
    def setUp(self):
        opts, self.omitted = settings({'PcdDefaultBootOsDefault': 0})
        self.opts = {o['id']: o for o in opts}

    def test_order_and_nothing_omitted(self):
        self.assertEqual(list(self.opts), ['BootStyle', 'DefaultBootOs', 'StartLast', 'OsPickerTimeout'])
        self.assertEqual(self.omitted, [])

    def test_variables_are_the_efivarstores(self):
        for o in self.opts.values():
            self.assertEqual(o['variable'], {'name': o['id'], 'guid': RK3576DXE, 'attributes': 7,
                                             'attributeNames': ['NV', 'BS', 'RT'], 'size': 1})
            self.assertEqual((o['standalone'], o['offset'], o['width']), (True, 0, 1))
            self.assertEqual((o['module'], o['formset']), ('RK3576Dxe', RK3576DXE))
            self.assertEqual(o['menu'], ['Boot Settings'])

    def test_default_boot_os(self):
        o = self.opts['DefaultBootOs']
        self.assertEqual(o['type'], 'oneof')
        self.assertEqual([v['value'] for v in o['values']], [0, 1, 2, 3, 4, 5, 255])
        self.assertEqual(o['values'][5]['label']['en-US'], 'Armbian (U-Boot)')
        self.assertEqual((o['default'], o['defaultSource']), (0, 'PcdDefaultBootOsDefault'))

    def test_picker_timeout(self):
        o = self.opts['OsPickerTimeout']
        self.assertEqual((o['type'], o['min'], o['max'], o['step'], o['default']), ('numeric', 0, 30, 1, 3))
        self.assertEqual(o['grayedOutWhen'], ['BootStyle@0 == 1'])
        self.assertEqual(o['prompt'], {'en-US': 'OS Selection Timeout'})

    def test_boot_style(self):
        o = self.opts['BootStyle']
        self.assertEqual([(v['value'], v['label']['en-US']) for v in o['values']],
                         [(0, 'Quick start (system picker)'), (1, 'Normal boot')])
        self.assertEqual(o['default'], 0)

    def test_start_last(self):
        o = self.opts['StartLast']
        self.assertEqual(([v['value'] for v in o['values']], o['default']), ([0, 1], 0))

    def test_page_missing_fails(self):
        ifr = rk3576dxe_ifr()
        with self.assertRaises(SystemExit):
            features.forms_settings([('RK3576Dxe', ifr, features.decode_ifr(ifr, STRINGS, 'RK3576Dxe'))], {})

    def test_missing_efivarstore_fails(self):
        ifr = boot_settings_ifr()
        with self.assertRaises(SystemExit):
            features.forms_settings([('SystemPickerLib', ifr, features.decode_ifr(ifr, STRINGS, 'x'))], {})


class UsbDiskWrite(unittest.TestCase):
    """What switches writing over USB 3 on in Maskrom Studio."""

    @staticmethod
    def card(request=1):
        b = b'USBDINFO' + struct.pack('<III', 1, 0x35760001, request)
        b = b.ljust(508, b'\0')
        return b + struct.pack('<I', zlib.crc32(b))

    def test_only_with_mode_card_and_own_id(self):
        own, none = (0x1d6b, 0x0104), bytes(512)
        f = features.usb_disk_write
        self.assertEqual(f(True, own, [self.card(), self.card()]), {'built': True, 'request': 1, 'usbId': '1d6b:0104'})
        self.assertEqual(f(True, (0x1209, 0x0001), [self.card()]), {'built': False})
        self.assertEqual(f(False, own, [self.card()]), {'built': False})
        self.assertEqual(f(True, None, [self.card()]), {'built': False})
        self.assertEqual(f(True, own, [self.card(), none]), {'built': False})
        self.assertEqual(f(True, own, [self.card()[:-1] + b'\0']), {'built': False})

    def test_row_in_the_notes_only_when_built(self):
        had = {k: {'built': True} for k, _ in features.FEATURES}
        doc = lambda **more: {'boards': {'A': {'features': dict(had, **more)}, 'B': {'features': had}}}
        self.assertNotIn('USB 3', features.notes_table(doc()))
        self.assertNotIn('USB 3', features.notes_table(doc(usbDiskWrite={'built': False})))
        self.assertIn('| USB disk mode, also for writing over USB 3 | yes | no |', features.notes_table(doc(usbDiskWrite={'built': True})))


if __name__ == '__main__':
    unittest.main()
