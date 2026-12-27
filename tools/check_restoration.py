# SPDX-License-Identifier: GPL-3.0-only
"""Check the embedded decoders and train one disposable 6x step."""
import os
from pathlib import Path
import sys
import tempfile
import zlib

AI = Path("/project/.ai")
STUDY = Path("research/realtime")
WEIGHTS = Path("src/resolution_weights.inc")
STILL = Path("src/still_weights.inc")
TRAVEL = Path("src/travel_weights.inc")
PORTRAIT = Path("src/small_portrait_weights.inc")
CHARACTER = Path("src/character_weights.inc")
REDRAW = Path("models/character-redraw.dat")
REFERENCE = STUDY / "references/interview-4k.png"


def check_paths():
    if Path(sys.prefix) != AI / "venv" or not os.statvfs("/project").f_flag & os.ST_RDONLY:
        sys.exit("Run this check through tools/restoration check.")
    for location in (Path.home(), Path(tempfile.gettempdir()), Path(sys.pycache_prefix),
                     Path(os.environ["XDG_CACHE_HOME"]), Path(os.environ["TORCH_HOME"])):
        if not location.resolve().is_relative_to(AI):
            sys.exit(f"Unexpected storage location {location}")
    with tempfile.TemporaryFile() as probe:
        probe.write(b"restoration")


def coefficients(np, path):
    data = path.read_text().split("{", 1)[1].split("}", 1)[0].replace("f", "")
    return np.fromstring(data.strip().rstrip(","), dtype=np.float32, sep=",")


def decoder(torch, np, path, channels, dilated=()):
    # Test the coefficients used by the player, even without the training files.
    values = coefficients(np, path)
    layers = []
    pos = 0
    for i, (inputs, outputs) in enumerate(zip(channels, channels[1:])):
        conv = torch.nn.Conv2d(inputs, outputs, 3, dilation=2 if i in dilated else 1)
        # Each GLSL output texture stores a vec4 bias then four kernels
        # interleaved in row, column, input, output order.
        for j in range(0, outputs, 4):
            end = pos + 4 + 36 * inputs
            weights = values[pos+4:end].reshape(3, 3, inputs, 4)
            with torch.no_grad():
                conv.weight[j:j+4].copy_(torch.from_numpy(weights).permute(3, 2, 0, 1))
                conv.bias[j:j+4].copy_(torch.from_numpy(values[pos:pos+4]))
            pos = end
        layers.append(conv)
        if i < len(channels) - 2:
            layers.append(torch.nn.LeakyReLU(0.1))
    if pos != len(values):
        sys.exit(f"Unexpected coefficients in {path}")
    print(f"Loaded {pos:,} weights from {path}")
    return torch.nn.Sequential(*layers)


def check_redraw(torch, np):
    """Check the model layout, frame ordering and exported OpenGL weights."""
    data = REDRAW.read_bytes()
    if len(data) != 18540448 or data[:8] != b"IN1DRGB1":
        sys.exit("Unexpected character redraw file.")
    count, crc = np.frombuffer(data, dtype="<u4", offset=8, count=2)
    if count != 79597 or crc != 0xa1c6e4fd or zlib.crc32(memoryview(data)[16:]) != crc:
        sys.exit("Incorrect character redraw checksum or motion count.")
    weights = torch.from_numpy(np.frombuffer(data, offset=16, count=1140, dtype="<f4").copy())
    layers = []
    for inputs, outputs in ((16, 32), (32, 16), (16, 4)):
        layer = torch.nn.Linear(inputs, outputs)
        end = outputs*(inputs+1)
        layer.bias.copy_(weights[:outputs])
        blocks = weights[outputs:end].reshape(-1, inputs, 4)
        layer.weight.copy_(blocks.transpose(1, 2).reshape(outputs, inputs))
        layers.append(layer)
        if outputs != 4:
            layers.append(torch.nn.LeakyReLU(.15))
        weights = weights[end:]
    features = 4*(672*864 + 336*432 + 512*256 + 256*128)
    fields = np.frombuffer(data, dtype="<f2", count=features, offset=16+1140*4)
    if not np.isfinite(fields).all():
        sys.exit("Invalid character material features.")
    start = 16 + 1140*4 + features*2
    dense = np.frombuffer(data, offset=start, count=660,
                          dtype=[("key", "<u8"), ("shot", "<u4"), ("flow", "<i2", 48*40*4)])
    tracks = np.frombuffer(data, offset=start+dense.nbytes, dtype=[("key", "<u8"), ("shift", "<i2", 4)])
    for entries in (dense, tracks):
        if not (entries["key"][1:] > entries["key"][:-1]).all():
            sys.exit("Character frame signatures out of order.")
    if (len(tracks) != count or dense["shot"].max() > 2 or
            not np.isin(dense["key"], tracks["key"]).all()):
        sys.exit("Missing character motion or invalid shot.")
    sample = torch.randn(512, 16)
    network = torch.nn.Sequential(*layers)
    cpu = network(sample)
    torch.testing.assert_close(network.cuda()(sample.cuda()).cpu(), cpu, rtol=1e-4, atol=1e-4)
    if not cpu.isfinite().all() or cpu.std() < .01:
        sys.exit("Unexpected character redraw output.")
    print(f"Checked RGB decoder, {len(tracks):,} signatures and {len(dense)} dense tracks in {REDRAW}")


def check_character(torch, np):
    # Reconstruct the column-major GLSL matrices independently of the trainer.
    weights = torch.from_numpy(coefficients(np, CHARACTER))
    if weights.numel() != 925 or not weights.isfinite().all():
        sys.exit("Unexpected character coefficients.")
    layers = []
    for inputs, outputs in ((32, 20), (20, 12), (12, 1)):
        layer = torch.nn.Linear(inputs, outputs)
        if outputs == 1:
            layer.weight.copy_(weights[:-1].reshape(1, inputs))
            layer.bias.copy_(weights[-1:])
        else:
            count = (inputs+1)*outputs
            layer.bias.copy_(weights[:outputs])
            kernel = weights[outputs:count].reshape(-1, inputs, 4)
            layer.weight.copy_(kernel.transpose(1, 2).reshape(outputs, inputs))
            weights = weights[count:]
        layers.extend((layer, torch.nn.Tanh() if outputs == 1 else torch.nn.LeakyReLU(.1)))
    network = torch.nn.Sequential(*layers)
    sample = torch.randn(256, 32)
    sample[0].zero_()
    expected = network(sample)*16
    result = network.cuda()(sample.cuda()).cpu()*16
    torch.testing.assert_close(result, expected, rtol=1e-4, atol=1e-4)
    if abs(result[0].item()) > 1e-4 or result.abs().max() > 16 or result.std() < .1:
        sys.exit("Unexpected flat-field or detail response from the character model.")
    print(f"Checked character restoration in {CHARACTER}")


def main():
    check_paths()
    import numpy as np
    from PIL import Image
    import torch
    from torch.nn import functional as F
    import torchvision

    if not torch.cuda.is_available():
        sys.exit("CUDA is unavailable. Check the NVIDIA driver and device access.")
    print(f"PyTorch {torch.__version__}, CUDA {torch.version.cuda}, {torch.cuda.get_device_name()}")
    print(f"TorchVision {torchvision.__version__}, NumPy {np.__version__}, Pillow {Image.__version__}")
    print(f"Model cache {torch.hub.get_dir()}")
    torch.manual_seed(42)
    torch.set_num_threads(2)
    model = decoder(torch, np, WEIGHTS, [8] + [24]*7 + [36])
    if REFERENCE.is_file():
        with Image.open(REFERENCE) as image:
            patch = torchvision.transforms.functional.center_crop(image, 204).convert("L")
        print(f"Sampled {REFERENCE}")
    else:
        patch = Image.fromarray(np.random.default_rng(42).integers(256, size=(204, 204), dtype=np.uint8))
        print("Using a synthetic test patch.")

    # Stand in for the 2x stage with a reduction of the same patch. Test all
    # 36 subpixels per cell, excluding the borders of the valid convolutions.
    target = torchvision.transforms.functional.pil_to_tensor(patch).unsqueeze(0).float() / 32
    raw = F.interpolate(target, size=34, mode="bicubic", antialias=True)
    guide = F.interpolate(target, size=68, mode="bilinear", antialias=True)
    fine = F.pixel_unshuffle(guide, 2)
    mean = fine.mean(dim=1, keepdim=True)
    low = torch.lerp(raw, mean, 0.79)
    center = low[:, :, 1:-1, 1:-1]
    neighbors = (low[:, :, 1:-1, :-2], low[:, :, 1:-1, 2:],
                 low[:, :, :-2, 1:-1], low[:, :, 2:, 1:-1])
    edges = torch.cat([center - neighbor for neighbor in neighbors], dim=1)
    weight = ((edges.abs().amax(dim=1, keepdim=True) * 32 - 0.5) / 6).clamp(0, 1)
    detail = (fine - mean)[:, :, 1:-1, 1:-1] * weight.square() * (3 - 2*weight)
    features = torch.cat((edges, detail), dim=1)
    base = F.interpolate(low, scale_factor=6, mode="bilinear", align_corners=False)
    residual = (target - base)[:, :, 54:-54, 54:-54]
    with torch.no_grad():
        expected = model(features)
    model.cuda()
    torch.backends.cudnn.conv.fp32_precision = "ieee"
    with torch.no_grad():
        check_character(torch, np)
        check_redraw(torch, np)
    # Indexed artwork uses RGB plus local brightness variation, producing
    # four subpixels for each color channel.
    still = decoder(torch, np, STILL, [4] + [24]*5 + [12])
    with torch.no_grad():
        rgb = (torch.rand(1, 3, 32, 32)*255 - 128)/32
        luma = (rgb * torch.tensor([.299, .587, .114]).view(1, 3, 1, 1)).sum(1, keepdim=True)
        contrast = luma - F.avg_pool2d(luma, 3, 1, 1, count_include_pad=False)
        sample = torch.cat((rgb, contrast), dim=1)
        reference = still(sample)
        prediction = still.cuda()(sample.cuda()).cpu()
        torch.testing.assert_close(prediction, reference, rtol=1e-4, atol=1e-5)
        if prediction.shape != (1, 12, 20, 20) or not prediction.isfinite().all():
            sys.exit("Unexpected still output.")
    travel = decoder(torch, np, TRAVEL, [8] + [24]*7 + [12])
    with torch.no_grad():
        sample = torch.randn(1, 8, 32, 32)*0.3
        sample[:, 7] = (sample[:, 7] > 0).float()
        reference = travel(sample)
        prediction = travel.cuda()(sample.cuda()).cpu()
        torch.testing.assert_close(prediction, reference, rtol=1e-4, atol=1e-5)
        if prediction.shape != (1, 12, 16, 16) or not prediction.isfinite().all():
            sys.exit("Unexpected travel output.")
    # Check all 16 brightness and eight chroma channels, including the two
    # dilated layers in the small portrait model.
    portrait = decoder(torch, np, PORTRAIT, [12] + [32]*10 + [24], dilated=(4, 6))
    with torch.no_grad():
        sample = torch.randn(1, 12, 50, 50) * 0.3
        reference = portrait(sample)
        prediction = portrait.cuda()(sample.cuda()).cpu()
        torch.testing.assert_close(prediction, reference, rtol=1e-4, atol=1e-5)
        if prediction.shape != (1, 24, 24, 24) or not prediction.isfinite().all():
            sys.exit("Unexpected small portrait output.")
    optimizer = torch.optim.Adam(model.parameters(), lr=1e-5)
    initial = model[0].weight.detach().clone()
    prediction = model(features.cuda())
    torch.testing.assert_close(prediction.detach().cpu(), expected, rtol=1e-4, atol=1e-5)
    loss = F.mse_loss(F.pixel_shuffle(prediction, 6), residual.cuda())
    loss.backward()
    optimizer.step()
    if torch.equal(initial, model[0].weight) or not all(p.isfinite().all() for p in model.parameters()):
        sys.exit("The CUDA optimizer step failed.")
    print("CPU and GPU predictions agree. CUDA training step passed. No weights saved.")


if __name__ == "__main__":
    main()
