# HybridPowerMon

English | [한국어](README.ko.md)

A [TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor) plugin for hybrid-graphics laptops (integrated GPU plus NVIDIA dGPU). It shows NVIDIA GPU usage, memory, temperature and power **without keeping the dGPU awake**, plus CPU package power and battery charge/discharge power.

| dGPU asleep (D3) | GPU under load |
|---|---|
| ![TrafficMonitor taskbar with the dGPU asleep](docs/taskbar-gpu-asleep.png) | ![TrafficMonitor taskbar with the GPU under load](docs/taskbar-gpu-load.png) |

HybridPowerMon items in these screenshots: CPU package power (first row, fourth column), and GPU temperature, GPU memory, GPU power and battery power (second row, from the second column). While the GPU sleeps they show `--`, `0.0 GB` and `0 W`. Battery power is `0.0 W` because the laptop was plugged in and full. The other items come from TrafficMonitor itself and another plugin.

## Why

On a hybrid laptop the NVIDIA GPU powers off (runtime D3) when nothing uses it. A monitor that reads the GPU directly every second wakes it each time. In testing this included `nvidia-smi`, TrafficMonitor's LibreHardwareMonitor-based HardwareMonitor plugin, and the PowerMon plugin's GPU items. Measured on one laptop (on battery, internal display, idle desktop):

| State | Whole-laptop battery draw |
|---|---|
| dGPU asleep (D3) | about 11 W |
| dGPU kept awake by a monitor polling NVML every second | 25 to 30 W |
| TrafficMonitor closed | 11.5 W |
| TrafficMonitor with HybridPowerMon | 11.7 W (NVIDIA 577), 11.1 W median (NVIDIA 621.40) |

With driver 621.40 (and, in the author's experience, drivers since the 580 series that support CUDA 13), a GPU woken only by NVML polling also stays in P0 with its memory at full clock (about 20 W for the GPU alone on an RTX 5070 Ti Laptop GPU). The same GPU idles at P8, 405 MHz memory and 4.3 W when an application holds it, and driver 577 idled at P8 under the same polling. So on recent drivers an NVML-polling monitor costs more than it used to.

## What it shows

| Item | Source | Wakes the dGPU? |
|---|---|---|
| GPU usage | Windows performance counter `GPU Engine` (busiest engine type, like Task Manager) | No |
| GPU dedicated memory used | Windows performance counter `GPU Adapter Memory` | No |
| GPU temperature and power | NVML, read **only while the GPU is already awake**; shows `--` and `0 W` while it sleeps | No |
| CPU package power | Windows performance counter `Energy Meter(RAPL_Package0_PKG)` (no extra driver) | No |
| Battery power | Battery class driver (`+` charging, `-` discharging) | No |

The tooltip shows the GPU power state (awake D0 or asleep D3), read from the PnP device property `DEVPKEY_Device_PowerData`, which does not wake the GPU.

Things that matter for the GPU to stay asleep, found while building this:

- An NVML session left open lets the driver wake the GPU every one to two minutes (battery idle 19.6 W instead of 11.7 W). HybridPowerMon closes the session right after each read.
- Calling `nvmlShutdown` while the GPU is already in D3 wakes it again. HybridPowerMon never touches NVML while the GPU sleeps.

## Install

1. Download `HybridPowerMon.dll` from [Releases](https://github.com/sungkwang/HybridPowerMon/releases) (or build it, see below).
2. Exit TrafficMonitor and copy `HybridPowerMon.dll` into TrafficMonitor's `plugins` folder. Optionally copy `HybridPowerMon.ini` next to it to change the settings below.
3. Start TrafficMonitor and turn on the HybridPowerMon items in the display settings for the taskbar window or the main window.
4. Turn off every other NVIDIA reading, or the GPU stays awake anyway: the GPU option of TrafficMonitor's own hardware monitoring, the GPU part of the LibreHardwareMonitor-based HardwareMonitor plugin (`IsGpuEnabled = false` in `HardwareMonitor.ini`), and similar options in other plugins.

TrafficMonitor loads plugins in alphabetical order and remembers display items by position. If you add HybridPowerMon to an existing setup and items move around, renaming the DLL so it sorts last (for example `zz_HybridPowerMon.dll`) keeps the other plugins' items in place.

Requirements: 64-bit Windows 10 or 11, TrafficMonitor 1.86 or later (plugin API 7), an NVIDIA driver (for `nvml.dll`). The CPU power item needs a CPU that exposes the Energy Meter counter (`Get-Counter '\Energy Meter(*)\Power'` lists it).

## Settings (`HybridPowerMon.ini`)

Restart TrafficMonitor after a change. Missing keys use the defaults.

| Key | Default | Meaning |
|---|---|---|
| `nvml_busy_interval` | 2 | Seconds between NVML reads while the GPU is busy |
| `nvml_idle_interval` | 10 | Seconds between NVML reads while the GPU is awake but idle (0 = once per wake) |
| `keep_nvml_open` | 0 | 1 keeps the NVML session open between reads. Not recommended: the driver then wakes the GPU often |
| `resend_on_wake` | 0 | HP OMEN only, see below |
| `resend_usage` | 5 | GPU usage (%) that counts as busy for `resend_on_wake` |
| `log` | 0 | 1 writes the state once per second to `HybridPowerMon.log` |

### HP OMEN option (`resend_on_wake`)

On an HP OMEN MAX 16 (BIOS F.07) with NVIDIA driver 577, the GPU stayed capped near 60 W after every runtime D3 wake until the GPU power setting was sent to the firmware again. With `resend_on_wake=1`, HybridPowerMon runs `HybridPowerMon-omen-resend.ps1` once when the GPU first gets busy after a wake. The script reads HP WMI command `0x21` and writes the same bytes back with `0x22`. Driver 621.40 (with NVIDIA Platform Controllers and Framework 620.67) fixed the cap, so the option is off by default.

Use it only on HP OMEN laptops, at your own risk: it writes a BIOS WMI setting and has been tested on one model. It needs `HybridPowerMon-omen-resend.ps1` in the `plugins` folder and TrafficMonitor running as administrator. Results go to `HybridPowerMon-omen-resend.log`.

## Diagnostic scripts (`tools/`)

PowerShell scripts that do not wake the GPU:

- `gpu-sleep-state.ps1`: prints each change of the NVIDIA GPU power state (D0/D3) for a while, with totals.
- `gpu-processes.ps1`: lists processes that use each GPU adapter (find what keeps the dGPU awake).
- `battery-idle.ps1`: on battery, logs whole-laptop discharge, GPU power state and CPU package power every 5 s and prints averages.

Check the GPU power state once:

```powershell
$id = (Get-PnpDevice -Class Display | Where-Object InstanceId -like 'PCI\VEN_10DE*').InstanceId
'D' + ([BitConverter]::ToInt32((Get-PnpDeviceProperty -InstanceId $id -KeyName DEVPKEY_Device_PowerData).Data, 4) - 1)
```

`nvidia-smi` is not a good check: running it wakes the GPU.

## Build

Needs Visual Studio 2022 or the Build Tools with the C++ workload.

```cmd
build.cmd
out\harness.exe "%CD%\out\HybridPowerMon.dll" 5
```

`harness.exe` loads the DLL the way TrafficMonitor does and prints the item values once per second.

## Tested on

HP OMEN MAX 16 (AMD Ryzen AI 7 350, NVIDIA GeForce RTX 5070 Ti Laptop GPU), Windows 11, TrafficMonitor 1.86, NVIDIA drivers 577.00 and 621.40. Other laptops should work if Windows exposes the counters above; reports are welcome.

## License

MIT, see `LICENSE`. `third_party/PluginInterface.h` is TrafficMonitor's plugin interface under the "Anti 996" License (`third_party/LICENSE-TrafficMonitor`).
