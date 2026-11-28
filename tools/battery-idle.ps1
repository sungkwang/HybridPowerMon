# Idle battery check: every 5 s log battery discharge (W), NVIDIA D-state and CPU package power, without waking the GPU.
# Usage (on battery): battery-idle.ps1 -Out idle.csv -Settle 60 -Measure 180
param([Parameter(Mandatory)][string]$Out, [int]$Settle = 60, [int]$Measure = 180)
$id = (Get-PnpDevice -Class Display | Where-Object InstanceId -like 'PCI\VEN_10DE*').InstanceId
'time,phase,discharge_w,power_online,gpu_dstate,cpu_pkg_w,battery_pct' | Out-File $Out -Encoding ascii
$start = Get-Date
while (((Get-Date) - $start).TotalSeconds -lt ($Settle + $Measure)) {
    $b = Get-CimInstance -Namespace root\wmi -ClassName BatteryStatus | Select-Object -First 1
    $d = [BitConverter]::ToInt32((Get-PnpDeviceProperty -InstanceId $id -KeyName DEVPKEY_Device_PowerData).Data, 4) - 1
    $cpu = (Get-Counter '\Energy Meter(RAPL_Package0_PKG)\Power').CounterSamples[0].CookedValue / 1000
    $pct = (Get-CimInstance Win32_Battery | Select-Object -First 1).EstimatedChargeRemaining
    $phase = if (((Get-Date) - $start).TotalSeconds -lt $Settle) { 'settle' } else { 'measure' }
    '{0:HH:mm:ss},{1},{2:N2},{3},D{4},{5:N2},{6}' -f (Get-Date), $phase, ($b.DischargeRate / 1000), $b.PowerOnline, $d, $cpu, $pct | Out-File $Out -Append -Encoding ascii
    Start-Sleep -Seconds 5
}
$rows = Import-Csv $Out | Where-Object phase -eq 'measure'
$s = $rows | ForEach-Object { [double]$_.discharge_w } | Measure-Object -Average -Minimum -Maximum
$c = $rows | ForEach-Object { [double]$_.cpu_pkg_w } | Measure-Object -Average
$d3 = @($rows | Where-Object gpu_dstate -eq 'D3').Count
'measure: {0} samples, battery avg {1:N2} W (min {2:N2}, max {3:N2}), CPU package avg {4:N2} W, GPU in D3 {5}/{0} samples' -f $s.Count, $s.Average, $s.Minimum, $s.Maximum, $c.Average, $d3
