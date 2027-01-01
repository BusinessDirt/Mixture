# Playable editor checks

Run from the repository root after the [native setup and build](../.github/BUILD.md). The editor uses the working directory's Assets folder. Use a disposable project to avoid overwriting an authoring scene. On macOS the Release path is shown below.

```sh
EDITOR="$PWD/bin/Release-macosx-AARCH64/Editor/Editor.app/Contents/MacOS/Editor"
python3 Scripts/python/SmokePlayable.py --editor "$EDITOR" --scenario reopen
python3 Scripts/python/SmokePlayable.py --editor "$EDITOR" --scenario play
```

Both checks start two editor processes. The save command imports a GLB and preserves its generated UUID, assigns material 72 and click 103, exercises undo and redo, and saves a parent and child. After moving both mesh and material with their sidecars, the next process checks UUIDs and hierarchy. The play scenario feeds synthetic actions through three 12-tick sessions, checks 0.2 units of movement and one nonzero offline click per session, and compares the saved file byte for byte. The check uses editor commands and bypasses mouse interactions. It cannot establish audible output or physical controller behavior.

## Manual controller and audio check

Create a new scratch project. The example below writes no files to the checkout.

```sh
PROJECT=$(mktemp -d)
PYTHONPATH=Scripts/python python3 - "$PROJECT" <<'PY'
from pathlib import Path
import shutil, sys
from PlayableFixture import TRIANGLE, stage_assets
project = Path(sys.argv[1])
stage_assets(project / "Assets", include_mesh=False)
shutil.copyfile(TRIANGLE, project / "triangle.glb")
PY
(cd "$PROJECT" && "$EDITOR")
```

1. Enter `triangle.glb` in the Content Browser and choose **Import Mesh**. Select the imported entity in the hierarchy. Move the default cube away if it obscures the triangle.
2. In the Inspector drop `Material/surface` on **Material** and `AudioClip/click.wav` on **Trigger clip**. Exactly one active renderer should have a clip.
3. Choose **File → Save Main.mxscene**, restart in the same directory, and choose **File → Open Main.mxscene**. The editor currently uses one project scene path. Saving replaces that file.
4. Choose **Play**. Move with the left stick or WASD. Press the south button or Space to hear the click. Verify typing and losing focus suppress input. Disconnect while moving, reconnect, and check that movement stops and a held button does not trigger a second click.
5. Stop and start twice more. Check the original transform, selection and assignment history. Record the OS, controller, audio output and observed result.

For the Shader Editor, open Default.slang or drop a registered shader. A failed preview must leave the previous rendering intact. The Script Editor accepts registered C# (`.cs`) files under `Assets/Script`. The script sidecar type is 7. Define a Player class derived from Script. Trusted code runs with your user permissions. Inspection and syntax checking do not execute the source. Only for a project you trust, select **File → Trust project scripts for next Play**. A scene change clears this grant. The Inspector binds **Player script** and numeric speed. See the [runtime contract](../docs/superpowers/specs/scripting-runtime.md).

### C# player check

The scratch project includes `Script/Player.cs` with GUID 104. Drop it on **Player script** and set **Speed** to 2. Enter `boost` under **Parameter**, click **Add float** and set its value to 1.5. Save and reopen. Check both values, inspect the source and choose **Compile without running**. An empty registered source also offers **Insert C# player template**.

For trusted code only, grant one Play session. At full horizontal input the fixture should move three units per second. An invalid edit should show compiler diagnostics and preserve the running player. Stop should restore the authoring transform. Remove `boost`, save and reopen, and verify the next trusted session uses two units per second.

## Native rendering evidence

See [graphics validation](GRAPHICS.md), [graph replay](Benchmarks/playable-handoffs.md), the [single-sample Metal reference](Benchmarks/PlayableMetal/reference.png) and its [timing manifest](Benchmarks/PlayableMetal/manifest.json). Recreate the image in a new directory with the Release build.

```sh
python3 Scripts/python/MetalReference.py bin/Release-macosx-AARCH64/Tests/Tests test-results/metal-reference
```

The recorded wall time includes waiting for an idle marker. This is an offscreen draw, with no swapchain, shadow pass or editor UI.

For the opt-in D3D12 diagnostic, use an interactive Windows desktop with Graphics Tools installed. Run once per adapter mode and retain both XML files. The factory still rejects D3D12 in the editor.

```powershell
$Tests = (Get-Item 'bin/Release-*/Tests/Tests.exe').FullName
foreach ($mode in @('hardware', 'warp')) {
    $env:MIXTURE_D3D12_TEST = $mode
    & $Tests '--gtest_filter=D3D12GraphicsTests.BootstrapResize' "--gtest_output=xml:test-results/d3d12-$mode.xml"
    if ($LASTEXITCODE -ne 0) { throw "D3D12 check failed for $mode" }
}
Remove-Item Env:MIXTURE_D3D12_TEST
```
