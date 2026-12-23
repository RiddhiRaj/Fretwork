"""Extract raw float tensors from either pinned torchcrepe checkpoint."""
import argparse
import hashlib
import os
from pathlib import Path
import pickletools
import tempfile
import zipfile


# Pinned checkpoint sizes and SHA-256 digests from maxrmorrison/torchcrepe.
SOURCES = {
    "tiny": (1962363, "d4993eea36ed1a0ad9ac549c740dae5265b049ce72004f00c2f59e01c0be8432"),
    "full": (88991291, "133225604dedd2e4005f8bbd1bd0a2ec073ba8b7a6cd31ff6d5edbbfa3539986"),
}


def verify(path, model):
    size, expected = SOURCES[model]
    if path.stat().st_size != size:
        raise ValueError(f"Expected the {size}-byte {model}.pth checkpoint")
    digest = hashlib.sha256()
    with path.open("rb") as source:
        while block := source.read(1024 * 1024):
            digest.update(block)
    if digest.hexdigest() != expected:
        raise ValueError(f"The {model}.pth checkpoint does not match the pinned digest")


def pack(path, model, destination):
    verify(path, model)
    # Read ZIP tensor storages without executing any pickle instructions.
    with zipfile.ZipFile(path) as z:
        names = {}
        name = None
        for op, value, _ in pickletools.genops(z.read("archive/data.pkl")):
            if op.name != "BINUNICODE":
                continue
            if "." in value and value.startswith(("conv", "classifier")):
                name = value
            if name and value.isdecimal():
                names[name] = value
                name = None

        def tensor(key, count):
            data = z.read("archive/data/" + names[key])
            if len(data) != count * 4:
                raise ValueError(key)
            temp.write(data)

        multiplier = 8 if model == "full" else 1
        temp = tempfile.NamedTemporaryFile(dir=destination.parent, delete=False)
        try:
            with temp:
                channels = 1
                for i, width in enumerate([128, 16, 16, 16, 32, 64], 1):
                    out = width * multiplier
                    prefix = f"conv{i}"
                    tensor(prefix + ".weight", out * channels * (512 if i == 1 else 64))
                    tensor(prefix + ".bias", out)
                    for key in ["weight", "bias", "running_mean", "running_var"]:
                        tensor(prefix + "_BN." + key, out)
                    channels = out
                tensor("classifier.weight", 256 * multiplier * 360)
                tensor("classifier.bias", 360)
            os.replace(temp.name, destination)
        finally:
            Path(temp.name).unlink(missing_ok=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("checkpoint", type=Path)
    parser.add_argument("--model", choices=SOURCES.keys(), default="tiny")
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    if args.model == "full" and args.output is None:
        parser.error("Specify --output for the optional Full weights")
    pack(args.checkpoint, args.model, args.output or Path(__file__).with_name("tiny.f32"))
