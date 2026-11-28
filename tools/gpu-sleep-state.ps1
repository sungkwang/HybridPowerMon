# Sample the NVIDIA GPU D-state (PnP power data, does not wake the GPU) every 250 ms and print each change.
param([int]$Seconds = 120)
$id = (Get-PnpDevice -Class Display | Where-Object InstanceId -like 'PCI\VEN_10DE*').InstanceId
$end = (Get-Date).AddSeconds($Seconds); $prev = -9; $since = Get-Date; $tot = @{}
while ((Get-Date) -lt $end) {
    $d = (Get-PnpDeviceProperty -InstanceId $id -KeyName DEVPKEY_Device_PowerData).Data
    $s = [BitConverter]::ToInt32($d, 4) - 1
    $now = Get-Date
    if ($s -ne $prev) {
        if ($prev -ge 0) { $tot[$prev] += ($now - $since).TotalSeconds; '{0:HH:mm:ss.f} D{1} after {2:N1}s in D{3}' -f $now, $s, ($now - $since).TotalSeconds, $prev }
        else { '{0:HH:mm:ss.f} start D{1}' -f $now, $s }
        $prev = $s; $since = $now
    }
    Start-Sleep -Milliseconds 250
}
$tot[$prev] += ((Get-Date) - $since).TotalSeconds
'totals: ' + (($tot.GetEnumerator() | Sort-Object Name | ForEach-Object { 'D{0}={1:N0}s' -f $_.Name, $_.Value }) -join ' ')
