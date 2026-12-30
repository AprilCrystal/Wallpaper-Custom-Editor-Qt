# Optional video support

WPE calls the adjacent FFmpeg executable in a separate process for video frame extraction and video editing, including trimming and re-encoding.
The optional program is independent of WPE's source license. It is not stored in the WPE repository.

The local Windows validation build used the unmodified 64-bit FFmpeg 7.1 essentials build
from gyan.dev, supplied by the locally installed imageio-ffmpeg package. Copyright © 2000–2024
the FFmpeg developers. Its build configuration includes GPL and version 3 support.
Run `ffmpeg.exe -version` and `ffmpeg.exe -L` for the installed build and its license.

- [FFmpeg project and source](https://ffmpeg.org/download.html)
- [Windows build provider](https://www.gyan.dev/ffmpeg/builds/)
- [GNU General Public License version 3](https://www.gnu.org/licenses/gpl-3.0.html)

The executable is selected at build time with WPE_FFMPEG. If you supply a different build,
check its own notices, configuration, corresponding source and distribution requirements.
