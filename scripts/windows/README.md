# Hantek 1008C driver on Windows

The `inspect-hantek-driver.ps1` script queries the connected USB device with VID/PID 0783:5725. If two instruments are connected, pass the exact device instance path with `-InstanceId`. Run the inspection before and after each driver change.

To investigate a passthrough interruption, run `.\scripts\windows\inspect-hantek-driver.ps1 -History`. The query includes disconnected instances and reports current presence, the parent hub, and the last arrival and removal times recorded by Windows in local time. Use `-InstanceId` to select one instance. History mode is read-only.

## Prepare the backup

Close Scope, LibreScope, and any USB capture tools. With the manufacturer's driver assigned to the device, use a new local directory for each export. Use `-WhatIf` to preview the operation.

```powershell
.\scripts\windows\inspect-hantek-driver.ps1
.\scripts\windows\inspect-hantek-driver.ps1 -ExportVendorDriver .work\backup-original -WhatIf
.\scripts\windows\inspect-hantek-driver.ps1 -ExportVendorDriver .work\backup-original
```

Check the package files and the signed catalog. Keep the backup.json manifest with the device instance, INF, version, and SHA-256 hashes. Windows assigns the published INF name locally.

## Assign WinUSB

Run the official Zadig utility as administrator and enable **Options → List All Devices**. Check the USB ID 0783:5725, existing driver, and target device. On the test VM, the device also appeared as YDJ-2088. Select WinUSB and click **Replace Driver**. Run the inspection again and confirm the same device instance, the WinUSB service, and a problem code of zero. With the instrument available, use the daemon to make a short Triggered capture with --verify.

## Restore the manufacturer's driver

Stop acquisition. In Device Manager, find the Hantek using its instance path on the **Details** tab. Use **Roll Back Driver** if available, or select **Update driver → Browse my computer for drivers → Let me pick from a list of available drivers on my computer → Have Disk**. Select hantek1008.inf from the exported package. After installation, run the inspection, check the DSO6CDE service and the provider and version in the manifest, and test a CH1 capture in Scope. Importing an INF with PnPUtil confirms that the package is present in the Driver Store.

The WinUSB association was validated in the Windows VM using libusb and a hardware capture. The restore package was exported and compared with the original. A bench test of returning to Scope after the switch is pending.

At the last inspection of the VM, the Driver Store contained `oem30.inf` (Hantek, `hantek1008.inf`) and `oem31.inf` (libwdi, `ydj-2088.inf`). The device was assigned to the latter and used the WinUSB service. These published INF names are specific to the VM. The terminal was running without administrator privileges, so reassignment still needs testing in an administrator session. The three backup files matched the Win10 distribution by SHA-256, and the catalog signature was validated. The report is at `.work/driver-backup/vendor-package-verification.json`.
