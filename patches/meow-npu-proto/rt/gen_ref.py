# gen_ref.py: DTLN-aec 128 reference vectors (OpenVINO CPU fp32) for npu-dtln-test. Output: ref/<name>.f32, 64 blocks.
import numpy as np, openvino as ov, os, sys
d = sys.argv[1] if len(sys.argv) > 1 else '.'
core = ov.Core(); cfg = {"INFERENCE_PRECISION_HINT": "f32"}
r1 = core.compile_model(d + '/model_128_1.onnx', 'CPU', cfg).create_infer_request()
r2 = core.compile_model(d + '/model_128_2.onnx', 'CPU', cfg).create_infer_request()
rng = np.random.default_rng(1234); fs = 16000; N = 64 * 128 + 512; t = np.arange(N) / fs
near = 0.05 * np.sin(2 * np.pi * 220 * t) * (1 + 0.5 * np.sin(2 * np.pi * 3 * t)) + 0.01 * rng.standard_normal(N)
far = 0.08 * np.sin(2 * np.pi * 440 * t + 1) + 0.02 * rng.standard_normal(N)
mic = (near + 0.3 * np.roll(far, 40)).astype(np.float32); ref = far.astype(np.float32)
st1 = np.zeros((1, 2, 128, 2), np.float32); st2 = np.zeros((1, 2, 128, 2), np.float32); recs = []
for b in range(64):
    ib = mic[b * 128:b * 128 + 512]; lb = ref[b * 128:b * 128 + 512]; X = np.fft.rfft(ib); L = np.fft.rfft(lb)
    mag = np.abs(X).astype(np.float32).reshape(1, 1, 257); lmag = np.abs(L).astype(np.float32).reshape(1, 1, 257)
    o = r1.infer({'input_3': mag, 'input_4': lmag, 'input_5': st1}); mask = o['Identity']; st1n = o['Identity_1']
    est = np.fft.irfft(X * mask.reshape(257)).astype(np.float32).reshape(1, 1, 512)
    o2 = r2.infer({'input_6': est, 'input_7': lb.reshape(1, 1, 512), 'input_8': st2})
    recs.append((mag, lmag, st1.copy(), mask, st1n, est, lb.reshape(1, 1, 512).copy(), st2.copy(), o2['Identity'], o2['Identity_1']))
    st1 = st1n; st2 = o2['Identity_1']
os.makedirs('ref', exist_ok=True)
for i, n in enumerate(['m1_in3', 'm1_in4', 'm1_in5', 'm1_out0', 'm1_out1', 'm2_in6', 'm2_in7', 'm2_in8', 'm2_out0', 'm2_out1']):
    np.concatenate([r[i].reshape(-1) for r in recs]).astype(np.float32).tofile('ref/' + n + '.f32')
