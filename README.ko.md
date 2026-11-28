# HybridPowerMon

[English](README.md) | 한국어

> 이 문서는 [README.md](README.md)(영어)를 번역한 것이며, 내용이 다르면 영어 원문을 기준으로 합니다.

하이브리드 그래픽 노트북(내장 GPU와 NVIDIA dGPU를 함께 쓰는 노트북)용 [TrafficMonitor](https://github.com/zhongyang219/TrafficMonitor) 플러그인입니다. NVIDIA GPU 사용률, 메모리, 온도, 전력을 **dGPU를 깨우지 않고** 표시하며, CPU 패키지 전력과 배터리 충전/방전 전력도 함께 보여 줍니다.

| dGPU 수면(D3) | GPU 부하 중 |
|---|---|
| ![dGPU가 잠든 상태의 TrafficMonitor 작업 표시줄](docs/taskbar-gpu-asleep.png) | ![GPU 부하 중인 TrafficMonitor 작업 표시줄](docs/taskbar-gpu-load.png) |

스크린샷에서 HybridPowerMon 항목은 첫째 줄 넷째 칸의 CPU 패키지 전력, 그리고 둘째 줄 둘째 칸부터의 GPU 온도, GPU 메모리, GPU 전력, 배터리 전력입니다. GPU가 자는 동안에는 `--`, `0.0 GB`, `0 W`로 표시됩니다. 배터리 전력이 `0.0 W`인 것은 전원을 연결한 채 완충 상태였기 때문입니다. 나머지 항목은 TrafficMonitor 자체와 다른 플러그인의 것입니다.

## 만든 이유

하이브리드 노트북의 NVIDIA GPU는 쓰는 프로그램이 없으면 전원이 꺼집니다(runtime D3). 그런데 GPU를 1초마다 직접 조회하는 모니터링 도구는 조회할 때마다 GPU를 깨웁니다. 시험에서는 `nvidia-smi`, TrafficMonitor의 LibreHardwareMonitor 기반 HardwareMonitor 플러그인, PowerMon 플러그인의 GPU 항목이 모두 그랬습니다. 노트북 한 대에서 측정한 값입니다(배터리 사용, 내장 화면, 바탕 화면 idle).

| 상태 | 노트북 전체 배터리 소모 |
|---|---|
| dGPU 수면(D3) | 약 11 W |
| NVML을 1초마다 조회하는 모니터가 dGPU를 깨워 둔 상태 | 25~30 W |
| TrafficMonitor 종료 | 11.5 W |
| TrafficMonitor와 HybridPowerMon | 11.7 W (NVIDIA 577), 중앙값 11.1 W (NVIDIA 621.40) |

드라이버 621.40에서는(작성자 경험으로는 CUDA 13을 지원하는 580 계열 이후 드라이버 전반에서) NVML 조회만으로 깨어난 GPU가 P0에 머물고 메모리도 최고 클럭을 유지합니다. RTX 5070 Ti Laptop GPU 기준으로 GPU 혼자 약 20 W를 씁니다. 같은 GPU라도 앱이 잡고 있을 때는 P8, 메모리 405 MHz, 4.3 W로 쉬고, 드라이버 577은 같은 조회 조건에서도 P8로 내려갔습니다. 그래서 최근 드라이버에서는 NVML로 조회하는 모니터의 전력 부담이 예전보다 큽니다.

## 표시 항목

| 항목 | 출처 | dGPU를 깨우는지 |
|---|---|---|
| GPU 사용률 | Windows 성능 카운터 `GPU Engine` (작업 관리자처럼 가장 바쁜 엔진 종류 기준) | 깨우지 않음 |
| GPU 전용 메모리 사용량 | Windows 성능 카운터 `GPU Adapter Memory` | 깨우지 않음 |
| GPU 온도와 전력 | NVML. **GPU가 이미 깨어 있을 때만** 읽고, 수면 중에는 `--`와 `0 W`로 표시 | 깨우지 않음 |
| CPU 패키지 전력 | Windows 성능 카운터 `Energy Meter(RAPL_Package0_PKG)` (별도 드라이버 불필요) | 깨우지 않음 |
| 배터리 전력 | 배터리 클래스 드라이버 (충전 `+`, 방전 `-`) | 깨우지 않음 |

툴팁에는 GPU 전원 상태(깨어 있음 D0, 수면 D3)가 나옵니다. 이 값은 PnP 장치 속성 `DEVPKEY_Device_PowerData`에서 읽으므로 GPU를 깨우지 않습니다.

만드는 과정에서 GPU가 잠든 상태를 유지하는 데 중요하다고 확인한 점은 다음과 같습니다.

- NVML 세션을 열어 두면 드라이버가 1~2분마다 GPU를 깨웁니다(배터리 idle 11.7 W 대신 19.6 W). HybridPowerMon은 조회 직후 바로 세션을 닫습니다.
- GPU가 이미 D3에 있을 때 `nvmlShutdown`을 호출하면 GPU가 다시 깨어납니다. HybridPowerMon은 GPU가 자는 동안 NVML을 전혀 건드리지 않습니다.

## 설치

1. [Releases](https://github.com/sungkwang/HybridPowerMon/releases)에서 `HybridPowerMon.dll`을 내려받습니다(직접 빌드하려면 아래 참고).
2. TrafficMonitor를 종료하고 `HybridPowerMon.dll`을 TrafficMonitor의 `plugins` 폴더에 복사합니다. 아래 설정을 바꾸려면 `HybridPowerMon.ini`도 같은 폴더에 복사합니다.
3. TrafficMonitor를 실행하고, 작업 표시줄 창이나 메인 창의 표시 설정에서 HybridPowerMon 항목을 켭니다.
4. 다른 NVIDIA 조회는 모두 끕니다. 하나라도 남아 있으면 GPU는 결국 깨어 있게 됩니다. TrafficMonitor 자체 하드웨어 모니터링의 GPU 옵션, LibreHardwareMonitor 기반 HardwareMonitor 플러그인의 GPU 부분(`HardwareMonitor.ini`의 `IsGpuEnabled = false`), 다른 플러그인의 비슷한 옵션이 여기에 해당합니다.

TrafficMonitor는 플러그인을 알파벳 순서로 불러오고 표시 항목을 순서 위치로 기억합니다. 기존 구성에 HybridPowerMon을 추가한 뒤 항목 위치가 뒤섞이면, DLL 이름을 맨 뒤에 정렬되도록 바꾸십시오(예: `zz_HybridPowerMon.dll`). 그러면 다른 플러그인 항목은 제자리에 남습니다.

필요한 환경: 64비트 Windows 10 또는 11, TrafficMonitor 1.86 이상(플러그인 API 7), NVIDIA 드라이버(`nvml.dll`). CPU 전력 항목은 Energy Meter 카운터를 제공하는 CPU에서만 나옵니다(`Get-Counter '\Energy Meter(*)\Power'`로 확인할 수 있습니다).

## 설정 (`HybridPowerMon.ini`)

바꾼 뒤에는 TrafficMonitor를 다시 시작해야 합니다. 없는 키는 기본값을 씁니다.

| 키 | 기본값 | 의미 |
|---|---|---|
| `nvml_busy_interval` | 2 | GPU가 바쁠 때 NVML 조회 간격(초) |
| `nvml_idle_interval` | 10 | GPU가 깨어 있지만 쉴 때 NVML 조회 간격(초, 0이면 깨어날 때 한 번만) |
| `keep_nvml_open` | 0 | 1이면 조회 사이에 NVML 세션을 유지합니다. 드라이버가 GPU를 자주 깨우므로 권장하지 않습니다 |
| `resend_on_wake` | 0 | HP OMEN 전용, 아래 참고 |
| `resend_usage` | 5 | `resend_on_wake`에서 바쁜 상태로 보는 GPU 사용률(%) |
| `log` | 0 | 1이면 매초 상태를 `HybridPowerMon.log`에 기록합니다 |

### HP OMEN 옵션 (`resend_on_wake`)

HP OMEN MAX 16(BIOS F.07)과 NVIDIA 드라이버 577 조합에서는, GPU가 runtime D3에서 깨어날 때마다 GPU 전력 설정을 펌웨어에 다시 보내기 전까지 약 60 W로 제한됐습니다. `resend_on_wake=1`로 두면 HybridPowerMon은 GPU가 깨어난 뒤 처음 바빠질 때 `HybridPowerMon-omen-resend.ps1`을 한 번 실행합니다. 이 스크립트는 HP WMI 명령 `0x21`로 값을 읽고 같은 바이트를 `0x22`로 다시 씁니다. 드라이버 621.40(NVIDIA Platform Controllers and Framework 620.67 포함)에서 이 제한이 해결됐으므로 기본값은 꺼져 있습니다.

HP OMEN 노트북에서만, 본인 책임으로 쓰십시오. BIOS WMI 설정에 값을 쓰는 기능이고 한 모델에서만 시험했습니다. `plugins` 폴더에 `HybridPowerMon-omen-resend.ps1`이 있어야 하고, TrafficMonitor가 관리자 권한으로 실행 중이어야 합니다. 결과는 `HybridPowerMon-omen-resend.log`에 남습니다.

## 진단 스크립트 (`tools/`)

GPU를 깨우지 않는 PowerShell 스크립트입니다.

- `gpu-sleep-state.ps1`: 일정 시간 동안 NVIDIA GPU 전원 상태(D0/D3)가 바뀔 때마다 출력하고, 상태별 합계를 보여 줍니다.
- `gpu-processes.ps1`: GPU 어댑터별로 사용 중인 프로세스를 나열합니다(dGPU를 깨워 두는 프로그램 찾기).
- `battery-idle.ps1`: 배터리 사용 중에 노트북 전체 방전량, GPU 전원 상태, CPU 패키지 전력을 5초마다 기록하고 평균을 출력합니다.

GPU 전원 상태를 한 번 확인하려면 다음을 실행합니다.

```powershell
$id = (Get-PnpDevice -Class Display | Where-Object InstanceId -like 'PCI\VEN_10DE*').InstanceId
'D' + ([BitConverter]::ToInt32((Get-PnpDeviceProperty -InstanceId $id -KeyName DEVPKEY_Device_PowerData).Data, 4) - 1)
```

`nvidia-smi`로 확인하면 안 됩니다. 실행하는 순간 GPU가 깨어납니다.

## 빌드

Visual Studio 2022 또는 Build Tools(C++ 워크로드)가 필요합니다.

```cmd
build.cmd
out\harness.exe "%CD%\out\HybridPowerMon.dll" 5
```

`harness.exe`는 TrafficMonitor와 같은 방식으로 DLL을 불러와 매초 항목 값을 출력합니다.

## 시험 환경

HP OMEN MAX 16(AMD Ryzen AI 7 350, NVIDIA GeForce RTX 5070 Ti Laptop GPU), Windows 11, TrafficMonitor 1.86, NVIDIA 드라이버 577.00과 621.40. 위 카운터를 Windows가 제공하는 노트북이라면 다른 모델에서도 동작할 것입니다. 사용 결과를 알려 주시면 반영하겠습니다.

## 라이선스

MIT, `LICENSE`를 참고하십시오. `third_party/PluginInterface.h`는 TrafficMonitor의 플러그인 인터페이스로, "Anti 996" License(`third_party/LICENSE-TrafficMonitor`)를 따릅니다.
