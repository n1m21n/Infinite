## What's new in v2.5.1

- Render 3D could come up empty on Macs in 2.5.0, and now draws again. The specular map added in 2.5.0 needed one texture more than Apple's OpenGL allows, so those Macs now render without it.
- Presets on many more nodes: 764 presets on 88 kinds of node, up from 142 on 15. Right-click a node and open Presets. There are filters, reverbs, delays, drives, limiters, EQs, pianos, strings, note tools, LFOs, blurs, glitches, noise, text, lights, cameras and more.
- Picking a preset keeps what you made: your text, font, files and canvas size stay.
- New drum voices in the sample generator: kick, snare, hat, clap and an acid bass. Mud and harshness are cut from the mix and the reverb, and melodic layers sit wider while the low end stays in the centre.
- Stereo: bass mono now narrows only the sides and leaves the middle of your sound untouched. Saved patches that use it can sound slightly different.
- Field Pixel: a line that depends only on time or a control no longer reads as 0 when it uses a function outside the basic ones, and an if block on such a line now runs. Some older Field pictures can look different.
- Windows: reverb and delay tails now fade out without the extra processor load that very quiet sound can cause.
- Faster Terrain and Displacement on every system. Faster sand, snow and liquid on Windows and Linux. The first synth you add appears faster.
- Render 3D draws depth, normals and its other passes together in one go, and uses less graphics memory when passes and anti-aliasing are on.
- A damaged 3D model file no longer crashes the app, and damaged WAV and AIFF files are read safely.
