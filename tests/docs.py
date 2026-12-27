"""Prepare the published Blood examples for the package consumer test."""
from pathlib import Path
import re
import sys


def snippets(path):
    return re.findall(r"^```blood\n(.*?)^```$", path.read_text(), re.M | re.S)


app = Path(sys.argv[1])
demo, queue = snippets(Path("README.md"))
(app / "demo.blood").write_text(demo)
(app / "readme_queue.blood").write_text(
    "namespace examples.guides\n"
    "pub fn readme_queue(mut player: mpv.Player, url: str, next_url: str) "
    "needs { mpv.Native } fails { mpv.Error } {\n"
    f"{queue}}}\n"
)
for guide in Path("docs").glob("*.md"):
    for index, code in enumerate(snippets(guide)):
        # Check each fragment in isolation with only the documented inputs.
        name = f"{guide.stem}_{index}"
        params = "token: str" if guide.stem == "network" else "mut p: mpv.Player"
        (app / f"{name}.blood").write_text(
            f"namespace examples.guides\n"
            f"pub fn {name}({params}) needs {{ mpv.Native }} fails {{ mpv.Error }} {{\n"
            f"{code}}}\n"
        )
