"""Write the 50 reference sentences and their expected sound as a C table."""
import json, pathlib, sys
here = pathlib.Path(__file__).parent
out = pathlib.Path(sys.argv[1])
out.mkdir(parents=True, exist_ok=True)
lines = (here / "sentences.txt").read_text().splitlines()
want = [l.split() for l in (here / "expected.txt").read_text().splitlines()]
assert len(lines) == len(want) == 50
rows = [f"{{{json.dumps(t)}, {n}u, {h}u}}," for t, (_, n, h) in zip(lines, want)]
(out / "table.h").write_text("\n".join(rows) + "\n")
