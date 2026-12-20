"""Use a temporary Web project to exercise capture on the largest pair ELF."""
import os
import sys
import tempfile
from pathlib import Path

from verify import ROOT, WEB
from verify_render import simulate


def fixture(output):
    os.environ.update(APP_ENV="testing", APP_DATA_DIR=str(output), TEMP=str(output), TMP=str(output))
    sys.path.insert(0, str(WEB))
    from tests.pet_editor.test_capture_game import CaptureGameTests
    api = CaptureGameTests()
    api.setUp()
    try:
        api.make_outfit_previews_exportable()
        state, art = api.configured()
        background = api.upload(target="full_screen_frame", size=(128, 160)).get_json()["asset"]
        state["capture_game"]["scene"].update(background=background["id"], tool=art["id"],
                                              duration=5, density=1, direction="right", pauseReading=True)
        for button in state["buttons"]:
            button["binding"] = {"type": "system_command", "id": "capture_game"}
        saved = api.client.put(api.endpoint(), json={"editor": state})
        api.assertEqual(saved.status_code, 200, saved.get_json())
        api.login(api.owner_id)
        bundle = output / "bundle.zip"
        with api.client.get(f"/api/admin/projects/{api.project_id}/export/sd-card") as response:
            api.assertEqual(response.status_code, 200, response.get_json())
            bundle.write_bytes(response.get_data())
        return bundle
    finally:
        api.tearDown()


if __name__ == "__main__":
    folder = Path(tempfile.mkdtemp(dir=ROOT / ".pio/verify"))
    print(folder, flush=True)
    bundle = fixture(folder)
    elf = ROOT / ".pio/verify/pair-capture_game+story_editor/project_58/firmware.elf"
    print(simulate(elf, folder, WEB, sleep=False, fault="stack", bundle=bundle))
