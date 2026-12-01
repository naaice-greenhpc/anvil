<img src="doc/logo/anvil-logo-check.svg" alt="anvil logo" width="128" align="right">

# anvil

Network-attached hardware-in-the-loop (HIL) library for video codec software, a 2D-DCT-II accelerator for FPGA, and the patches that connect both to JVET-AN0267.

| Where | What |
|---|---|
| `lib/` | the HIL library (client, RPC pool, software NAA) and `naahil_loopback`, an RDMA round-trip test |
| `patches/jvet-an0267/` | patches that offload the encoder's forward 2D-DCT-II to a network-attached accelerator |
| `bitstreams/agilex_ia_840f/accelerator.json` | clock rate of the accelerator, read by the host |
| [latest release](https://github.com/naaice-greenhpc/anvil/releases/latest) | `Dct2TransformNAA.sof` for the Agilex IA-840F, 430 MHz, all coefficients. Its notes name the accelerator commit and the SHA-256. |

## Requirements

Linux, a C++17 compiler, CMake 3.17 and the `libibverbs` and `librdmacm` headers from rdma-core. The first configure fetches the NAAICE communication library, nlohmann/json and microlog from GitHub. Running a call needs an RDMA device, a RoCE NIC for example, on the host, for the FPGA as well as for the software NAA.

## Library

```
cmake -S lib -B build && cmake --build build
```

`build/naahil_loopback server` on one host and `NAA_HIL_CONFIG=<json> build/naahil_loopback client` on another check the RDMA round trip.

## 2D-DCT-II HIL verification for JVET-AN0267

JVET-AN0267, the NextSoftware2 version of the JVET Call for Evidence responses, is not public. It is hosted at `https://vcgit.hhi.fraunhofer.de/jvet-ahg-ecbvc/JVET-AN0267.git`, which needs an account on vcgit.hhi.fraunhofer.de with access to the `jvet-ahg-ecbvc` group. Without one the patches cannot be applied.

```
git clone https://vcgit.hhi.fraunhofer.de/jvet-ahg-ecbvc/JVET-AN0267.git
cd JVET-AN0267
git checkout 8b27d13
git am /path/to/anvil/patches/jvet-an0267/*.patch
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DNX2_HIL_NAA=ON -DNX2_ANVIL_DIR=/path/to/anvil
cmake --build build --target EncoderApp SwNaaApp
```

`--NaaHilMode` selects where the transform runs: 0 in the codec without offloading, 1 on the accelerator named in `NAA_HIL_CONFIG`, 2 in a local software kernel. 10-bit blocks from 4x4 to 64x64 are offloaded. A build with `NX2_HIL_NAA` off is the unchanged codec.

## Running

`NAA_HIL_CONFIG` is JSON, inline or the path of a file:

```json
{
  "local_ip": "10.0.0.1",
  "addresses": [
    {
      "ip": "10.0.0.2",
      "socket_id": 1,
      "capability_id": 2,
      "accelerator_description": "bitstreams/agilex_ia_840f/accelerator.json"
    }
  ]
}
```

`local_ip` is the RDMA interface of the host and `ip` that of the accelerator. `capability_id` 2 is the 2D-DCT-II. The ids 0 and 1 are reserved for the neural-network intra prediction (NNIP), which is not released. `socket_id` 1 addresses the FPGA. For `SwNaaApp`, which serves the same kernel over RDMA in place of an FPGA, leave out `socket_id` and set an empty `accelerator_description`.

On hardware, program the FPGA with the `.sof` from the release using the Quartus Programmer, then encode with `--NaaHilMode=1`. The encoded stream must be identical to the one of `--NaaHilMode=0`:

```
bin/EncoderAppStatic -c cfg/encoder_intra_nx2.cfg -c cfg/per-sequence/BQSquare.cfg \
  --InputFile=<yuv> -q 32 -b out.bin --NaaHilMode=1
```

The encoder writes one 16-byte record per call to `dct2Immediates.bin`: the invoke immediate and the kernel cycles as `uint32`, then the round-trip and hardware time in ns as `float`.
