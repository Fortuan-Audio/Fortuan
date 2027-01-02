#!/usr/bin/env python3
# Unmix, the cleanest band: makes the two graphs in native/app/ai/graphs/ for Meta's Stem Fission v1-Small (code and weights MIT).
# The graphs hold NO weights: they read them straight out of the two published .pt files, which keep their numbers
# uncompressed (ai/unmix.cpp downloads them as they are).
# Why our own graphs: a plain export writes every attention table out in full, 2 GB each, and a split may not take the computer
# down. Here each block works through its batch in pieces, and attention uses ONNX Runtime's own small-block way.
#   pip install torch torchaudio onnx onnxruntime==1.22.0; a copy of github.com/facebookresearch/stem-fission beside it
#   python3 tools/native-app/make_fission_graphs.py <stem-fission folder> <folder with the two .pt files> [out folder]
# It runs both graphs beside the PyTorch model and prints how equal they are.
import gzip, os, sys, tempfile, zipfile

import onnx
import torch
import torch.nn.functional as F
from onnx import TensorProto, helper
from torch import nn

ENC, SEP = 'stem-fission-v1-Small-encoder-da2aaa09.pt', 'stem-fission-v1-Small-separator-967e9642.pt'
FRAMES, BINS, MEL = 801, 1025, 800  # 8 s at 44100 Hz: frames of the separator, its bins; frames of the encoder's picture
PIECES = 8


plain = F.scaled_dot_product_attention


class Mha(torch.autograd.Function):  # q, k, v: [batch, steps, heads * size]
    @staticmethod
    def forward(ctx, q, k, v, heads):
        q, k, v = [x.unflatten(-1, (heads, -1)).transpose(1, 2) for x in (q, k, v)]
        return plain(q, k, v).transpose(1, 2).flatten(-2)

    @staticmethod
    def symbolic(g, q, k, v, heads):
        return g.op('com.microsoft::MultiHeadAttention', q, k, v, num_heads_i=heads).setType(v.type())


def attention(q, k, v, attn_mask=None):  # [batch, heads, steps, size]
    if attn_mask is not None:
        return torch.softmax(q @ k.transpose(-1, -2) * q.shape[-1] ** -.5 + attn_mask, -1) @ v
    heads = int(q.shape[1])
    flat = [x.transpose(1, 2).flatten(-2) for x in (q, k, v)]
    return Mha.apply(*flat, heads).unflatten(-1, (heads, -1)).transpose(1, 2)


def turn(angles): return torch.stack((angles.cos(), angles.sin()), -1)  # real numbers: ONNX knows no complex ones


def turned(x, rotary):
    u, v = x.unflatten(-1, (-1, 2)).unbind(-1)
    c, s = rotary.unbind(-1)
    return torch.stack((u * c - v * s, v * c + u * s), -1).flatten(-2)


def table(length, device):  # separator._rotary, in real numbers all the way
    f = 10000 ** (-torch.arange(0, 64, 2, dtype=torch.float32) / 64)
    return turn(torch.arange(int(length), dtype=torch.float32)[:, None] * f)


def rms(self, x): return x / torch.sqrt((x * x).mean(-1, keepdim=True) + self.eps) * self.weight


def in_pieces(cls, dim):  # the same work, a part of the batch at a time
    whole = cls.forward

    def forward(self, x, *rest):
        n = int(x.shape[dim])
        if n < PIECES * 2: return whole(self, x, *rest)
        sizes = [n // PIECES + (i < n % PIECES) for i in range(PIECES)]
        return torch.cat([whole(self, p, *rest) for p in x.split(sizes, dim)], dim)
    cls.forward = forward


class Enc(nn.Module):
    def __init__(s, m): super().__init__(); s.m = m
    def forward(s, mel):
        x = s.m._interpolate(s.m._encode(mel), MEL)
        return F.layer_norm(x, (x.shape[-1],))


class Sep(nn.Module):
    def __init__(s, m): super().__init__(); s.m = m
    def forward(s, spec, features):
        r = [a(features[:, ::k]) for a, k in zip(s.m.adapters, (1, *s.m.config.strides))]
        return s.m._transform(spec, r, None)


def where(path):  # name of a tensor -> its place in the published file
    raw = torch.load(path, map_location='cpu', weights_only=True, mmap=True)
    z, at = zipfile.ZipFile(path), {}
    with open(path, 'rb') as f:
        for i in z.infolist():
            assert i.compress_type == 0
            f.seek(i.header_offset + 26)
            a, b = (int.from_bytes(f.read(2), 'little') for _ in range(2))
            at[i.filename] = (i.header_offset + 30 + a + b, i.file_size)
    data = sorted((v for k, v in at.items() if '/data/' in k))
    by = {}
    with open(path, 'rb') as f:
        for k, t in raw.items():  # the archive does not say which entry a tensor is: found by its bytes
            want = t.contiguous().numpy().tobytes()
            for o, n in data:
                if n != len(want): continue
                f.seek(o)
                if f.read(min(64, n)) != want[:64]: continue
                f.seek(o)
                if f.read(n) == want: by[k] = (o, n); break
            assert k in by and t.dtype == torch.float32, k
    return by


def once(g):  # equal constants only once: every piece brought its own copy of the same tables
    first, same, nodes = {}, {}, []
    for n in g.node:
        for i, x in enumerate(n.input): n.input[i] = same.get(x, x)
        if n.op_type == 'Constant':
            k = n.attribute[0].SerializeToString()
            if k in first: same[n.output[0]] = first[k]; continue
            first[k] = n.output[0]
        nodes.append(n)
    del g.node[:]
    g.node.extend(nodes)


def open_sizes(m):
    """Sizes that are known beforehand make ONNX Runtime plan to use the memory of one value for the next of the same size, and
    keep it until the last of them: 7.9 GB for a graph whose values never need more than 1.3. So every size goes through an
    input that is always 1. Same sound, 1.9 GB."""
    g = m.graph
    consts = {n.output[0] for n in g.node if n.op_type == 'Constant'}
    made, nodes = {}, []
    g.input.append(helper.make_tensor_value_info('one', TensorProto.INT64, [1]))
    for n in g.node:
        if n.op_type == 'Reshape' and n.input[1] in consts:
            s = n.input[1]
            if s not in made:
                made[s] = f'open_{len(made)}'
                nodes.append(helper.make_node('Mul', [s, 'one'], [made[s]]))
            n.input[1] = made[s]
        nodes.append(n)
    del g.node[:]
    g.node.extend(nodes)
    del g.value_info[:]
    for v in list(g.input) + list(g.output):
        if v.name != 'one':
            for d in v.type.tensor_type.shape.dim: d.Clear()


def make(mod, example, name, weights, places, ins, outs, folder):
    path = os.path.join(folder, name)
    torch.onnx.export(mod, example, path, opset_version=17, do_constant_folding=False, input_names=ins, output_names=outs, dynamo=False,
                      custom_opsets={'com.microsoft': 1}, export_params=False)
    m = onnx.load(path)
    g = m.graph
    shapes = {'m.' + k: v for k, v in mod.m.state_dict().items()}
    keep = [v for v in g.input if v.name in ins]
    for v in g.input:  # without weights the exporter makes every one of them an input
        if v.name in ins: continue
        k = v.name[2:]
        t = TensorProto(name=v.name, data_type=TensorProto.FLOAT, dims=shapes[v.name].shape, data_location=TensorProto.EXTERNAL)
        for a, b in (('location', weights), ('offset', str(places[k][0])), ('length', str(places[k][1]))):
            x = t.external_data.add()
            x.key, x.value = a, b
        g.initializer.append(t)
    del g.input[:]
    g.input.extend(keep)
    once(g)
    open_sizes(m)
    for n in m.graph.node: n.doc_string = ''
    onnx.save(m, path)
    print(name, len(m.graph.node), 'nodes,', os.path.getsize(path), 'bytes,', len(g.initializer), 'weights')
    return path


def main():
    sys.path[:0] = [sys.argv[1]]
    from stem_fission import encoder, separator
    from stem_fission.models import MODELS
    spec = MODELS['v1-Small']
    files = sys.argv[2]
    out = sys.argv[3] if len(sys.argv) > 3 else os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../native/app/ai/graphs')
    mel, x = torch.randn(1, MEL, 128), torch.randn(1, 4, FRAMES, BINS)

    def load(cls, config, name):
        with torch.device('meta'): net = cls(config)
        net.load_state_dict(torch.load(os.path.join(files, name), map_location='cpu', weights_only=True, mmap=True), assign=True)
        return net.eval().requires_grad_(False)

    def write(net, example, name, file, ins, outs):
        with tempfile.TemporaryDirectory() as d:
            p = make(net, example, name + '.onnx', file, where(os.path.join(files, file)), ins, outs, d)
            with open(os.path.join(out, 'fission-' + name + '.onnx.gz'), 'wb') as f:  # the app expects the plain header of 10 bytes: no name, no time
                f.write(gzip.compress(open(p, 'rb').read(), 9, mtime=0))

    with torch.no_grad():
        enc = load(encoder.AudioEncoder, spec.encoder, ENC)
        feat = Enc(enc)(mel)
        for q in (encoder, separator): q.rotary_embedding, q.apply_rotary = turn, turned
        F.scaled_dot_product_attention = attention
        write(Enc(enc), (mel,), 'encoder', ENC, ['mel'], ['features'])
        del enc
        from stem_fission import rotary
        F.scaled_dot_product_attention = plain
        separator.rotary_embedding, separator.apply_rotary = rotary.rotary_embedding, rotary.apply_rotary
        sep = load(separator.Separator, spec.separator, SEP)
        want = Sep(sep)(x, feat)
        separator._rotary, separator.apply_rotary = table, turned
        F.scaled_dot_product_attention = attention
        nn.RMSNorm.forward = rms
        in_pieces(separator.TransformerBlock, 0)
        in_pieces(separator.SpectralAttention, 1)
        write(Sep(sep), (x, feat), 'separator', SEP, ['spec', 'features'], ['masks'])
    torch.save({'mel': mel, 'x': x, 'feat': feat, 'want': want}, os.path.join(out, 'check.pt')) if len(sys.argv) > 3 else None


if __name__ == '__main__':
    main()
