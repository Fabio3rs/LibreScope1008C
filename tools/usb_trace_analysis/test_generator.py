import hashlib
import unittest

from tools.usb_trace_analysis.generator import analyze


class GeneratorUploadTest(unittest.TestCase):
    def test_boundary_uploads_with_output_disabled(self):
        for count in (63, 1440):
            with self.subTest(count=count):
                positions = bytes((73 * i + 19 * (i // 256)) & 255 for i in range(count))
                transfers = [(b"\xbb\x08\x00", b"\xbb"),
                             (b"\xbf" + count.to_bytes(2, "little"), b"\xbf")]
                for index, offset in enumerate(range(0, count, 62), 1):
                    body = positions[offset:offset + 62].ljust(62, b"\0")
                    transfers.append((bytes((0xB8, index)) + body, b"\xb8"))

                rows = []
                for command, ack in transfers:
                    frame = len(rows) + 1
                    rows.extend([(frame, "0x02", command), (frame + 1, "0x81", ack)])

                upload = list(analyze(rows))[-1]
                self.assertEqual(upload["event"], "upload")
                self.assertEqual(upload["positions"], count)
                self.assertEqual(upload["chunks"], (count + 61) // 62)
                self.assertIs(upload["output_enabled_at_bf"], False)
                self.assertTrue(upload["final_padding_zero"])
                self.assertEqual(upload["payload_sha256"], hashlib.sha256(positions).hexdigest())

                incomplete = list(analyze(rows[:-1]))
                self.assertFalse(any(event["event"] == "upload" for event in incomplete))
                self.assertEqual(incomplete[-2]["event"], "missing_reply")
                self.assertEqual(incomplete[-1], {
                    "event": "incomplete_upload", "positions": count, "received": offset,
                })
