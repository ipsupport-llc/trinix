"""convert.py OUTDIR - TriLM 99M (SpectraSuite, Apache 2.0) -> a TLM1 model for trinix.

Downloads the Hugging Face checkpoint (a pinned revision) into OUTDIR/hf
unless it is there, then writes OUTDIR/trilm99m.tlm (27-trit words in
BCT form, 8 bytes a word: `tfs put` turns them into trytes for a trivm
disk and stores the bytes as they are for a riscv64 one, and the
loader reads either form, <tnn.h>) next to the license and a NOTICE.
Needs numpy only.

What is converted (nn/README.md):
- the 112 linear layers are ternary in the checkpoint: {-1, 0, +1} times
  one fp16 scale per matrix. They are packed 27 trits per word, as they
  are, with the scale as a mantissa and a power of 3;
- the embedding table: 9-trit integers (one tryte) per value, a scale
  per row; trinix reads one row per token from the file;
- the LM head (not tied to the embeddings): HP-trit integers per value
  (default 4: -40..40), a scale per row, stored as HP trit planes;
- the RMSNorm weights: integers, a power-of-3 unit per vector;
- tables: exp(-u), RoPE cos/sin for CTX positions;
- the tokenizer: vocab as bytes, merges as id triples, character classes
  for the pre-tokenizer, the added tokens.
"""
import json
import os
import sys
import urllib.request

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tlm  # noqa: E402

REPO = "SpectraSuite/TriLM_99M_Unpacked"
REV = "61cd2c766000fc544595d6570ad1990017d0cb43"
FILES = ["config.json", "model.safetensors", "tokenizer.json"]


def fetch(dst):
    os.makedirs(dst, exist_ok=True)
    for f in FILES:
        p = os.path.join(dst, f)
        if os.path.exists(p):
            continue
        url = f"https://huggingface.co/{REPO}/resolve/{REV}/{f}"
        print("fetch", url, flush=True)
        urllib.request.urlretrieve(url, p + ".part")
        os.rename(p + ".part", p)


def safetensors(path):
    with open(path, "rb") as f:
        n = int.from_bytes(f.read(8), "little")
        hdr = json.loads(f.read(n))
        base = 8 + n
        out = {}
        for k, v in hdr.items():
            if k == "__metadata__":
                continue
            assert v["dtype"] == "F16", (k, v["dtype"])
            a, b = v["data_offsets"]
            f.seek(base + a)
            out[k] = np.frombuffer(f.read(b - a), dtype="<f2").reshape(v["shape"]).astype(np.float32)
    return out


def ternary(w, name):
    """w = s * T: the scale and the trits; fails if w is not ternary"""
    a = np.unique(np.abs(w))
    a = a[a != 0]
    assert len(a) == 1, f"{name}: not ternary ({len(a)} magnitudes)"
    return float(a[0]), np.sign(w).astype(np.int64)


def rowquant(w, lim):
    """per-row absmax integers -lim..lim and the row scales (as tf)"""
    tfs = [tlm.tf_float(float(x) / lim) for x in np.abs(w).max(1)]
    s = np.array([tlm.tf_value(t) if t[0] else 1.0 for t in tfs])
    q = np.clip(np.round(w / s[:, None]), -lim, lim).astype(np.int64)
    return q, tfs


def normvec(g):
    """g as integers in units of 3^-G, |g| < 3^12"""
    G = 0
    while np.abs(g).max() * 3.0 ** (G + 1) < 3 ** 12:
        G += 1
    while np.abs(g).max() * 3.0 ** G >= 3 ** 12:
        G -= 1
    return np.concatenate([[G], np.round(g * 3.0 ** G).astype(np.int64)])


def bytes_to_unicode():
    """GPT-2's byte <-> printable character map"""
    bs = list(range(33, 127)) + list(range(161, 173)) + list(range(174, 256))
    cs = bs[:]
    n = 0
    for b in range(256):
        if b not in bs:
            bs.append(b)
            cs.append(256 + n)
            n += 1
    return dict(zip(cs, bs))


def cclass():
    """per code point 0..9841: 0 other, 1 letter, 2 number, 3 white space"""
    import unicodedata
    out = []
    for c in range(9842):
        ch = chr(c)
        cat = unicodedata.category(ch)
        out.append(3 if ch.isspace() else 1 if cat[0] == "L" else 2 if cat[0] == "N" else 0)
    return out


def tokenizer(path, vocab_rows):
    t = json.load(open(path, encoding="utf-8"))
    u2b = bytes_to_unicode()
    vocab = t["model"]["vocab"]
    ntok = max(max(vocab.values()), max(a["id"] for a in t["added_tokens"])) + 1
    assert ntok <= vocab_rows
    toks = [b""] * ntok
    for s, i in vocab.items():
        toks[i] = bytes(u2b[ord(c)] for c in s)
    added = []
    for a in t["added_tokens"]:
        toks[a["id"]] = a["content"].encode("utf-8")
        added.append(a["id"])
    ids = {s: i for s, i in vocab.items()}
    merges = []
    for m in t["model"]["merges"]:
        a, b = m.split(" ") if isinstance(m, str) else m
        merges.append((ids[a], ids[b], ids[a + b]))
    off = np.cumsum([0] + [len(x) for x in toks])
    data = np.frombuffer(b"".join(toks), dtype=np.uint8).astype(np.int64)
    words = np.concatenate([off, tlm.pack_trytes(data), np.array(merges).reshape(-1),
                            tlm.pack_trytes(cclass()), [len(added)], added])
    return ntok, len(merges), words


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else "out/trilm"
    ctx = int(os.environ.get("TRILM_CTX", "256"))
    aplanes = int(os.environ.get("TRILM_APLANES", "5"))
    hplanes = int(os.environ.get("TRILM_HPLANES", "4"))
    src = os.path.join(out, "hf")
    fetch(src)
    cfg = json.load(open(os.path.join(src, "config.json")))
    assert cfg["model_type"] == "llama" and not cfg["tie_word_embeddings"]
    dim, nl, nh = cfg["hidden_size"], cfg["num_hidden_layers"], cfg["num_attention_heads"]
    hd, ffn, vocab = dim // nh, cfg["intermediate_size"], cfg["vocab_size"]
    assert cfg["num_key_value_heads"] == nh
    w = safetensors(os.path.join(src, "model.safetensors"))
    print("loaded", len(w), "tensors", flush=True)

    body = []
    scales = []
    for i in range(nl):
        p = f"model.layers.{i}."
        body.append(normvec(w[p + "input_layernorm.weight"]))
        body.append(normvec(w[p + "post_attention_layernorm.weight"]))
        for n in ["self_attn.q_proj", "self_attn.k_proj", "self_attn.v_proj", "self_attn.o_proj",
                  "mlp.gate_proj", "mlp.up_proj", "mlp.down_proj"]:
            s, t = ternary(w[p + n + ".weight"], p + n)
            scales.append(s)
            m, e = tlm.tf_float(s)
            body += [np.array([m, e, t.shape[0], t.shape[1]]), tlm.pack_trits(t).reshape(-1)]
    final = normvec(w["model.norm.weight"])
    hlim = (3 ** hplanes - 1) // 2
    hq, htf = rowquant(w["lm_head.weight"], hlim)
    head = [np.array(htf, dtype=np.int64).reshape(-1)]
    r = hq.copy()
    for i in range(hplanes):            # balanced trit i of every value
        d = (r + 1) % 3 - 1
        head.append(tlm.pack_trits(d).reshape(-1))
        r = (r - d) // 3
    head = np.concatenate(head)
    eq, etf = rowquant(w["model.embed_tokens.weight"], tlm.TQ)
    ew = (dim + 2) // 3
    pad = np.zeros((vocab, ew * 3), dtype=np.int64)
    pad[:, :dim] = eq
    pad = pad.reshape(vocab, ew, 3)
    emb = np.concatenate([np.array(etf, dtype=np.int64),
                          pad[:, :, 0] + pad[:, :, 1] * 19683 + pad[:, :, 2] * 19683 ** 2], 1).reshape(-1)
    eh, el, cos, sin = tlm.tables(ctx, hd, cfg["rope_theta"])
    tab = np.concatenate([eh, el, cos.reshape(-1), sin.reshape(-1)])
    body = np.concatenate(body)
    ntok, nmerge, tok = tokenizer(os.path.join(src, "tokenizer.json"), vocab)

    secs = [tab, body, final, head, emb, tok]
    off, pos = [], tlm.HDR
    for s in secs:
        off.append(pos)
        pos += len(s)
    hdr = [0] * tlm.HDR
    hdr[0:15] = [tlm.MAGIC, tlm.VERSION, dim, nl, nh, hd, ffn, vocab, ctx, aplanes, hplanes,
                 tlm.NEXP, cfg["eos_token_id"], ntok, nmerge]
    hdr[16:23] = off + [pos]
    name = "TriLM-99M"
    hdr[32:32 + len(name)] = [ord(c) for c in name]
    path = os.path.join(out, "trilm99m.tlm")
    with open(path + ".part", "wb") as f:
        for s in [hdr] + secs:
            f.write(tlm.to_bct(np.array(s, dtype=np.int64)).astype("<u8").tobytes())
    os.rename(path + ".part", path)
    print(f"{path}: {pos} words ({pos * 3} trytes): body {len(body)}, head {len(head)}, "
          f"embeddings {len(emb)}, tokenizer {len(tok)}; matrix scales {min(scales):.4f}..{max(scales):.4f}")


if __name__ == "__main__":
    main()
