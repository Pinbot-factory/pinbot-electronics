# TI DRB0008J package assets

Created 2026-10-15 for TPS7A2133PQWDRBRQ1.

- Dimensional source: TI TPS7A21-Q1 datasheet, revision D, package drawing DRB0008J / 4225036/A (June 2019), https://www.ti.com/lit/ds/symlink/tps7a21-q1.pdf.
- `TI_DRB0008J.step`: newly generated nominal mechanical model, not a TI-supplied model. Body 3 × 3 × 0.95 mm; lead pitch 0.65 mm; lead width 0.31 mm, length 0.4 mm; exposed pad 1.65 × 2.4 mm; pin-1 mark at upper left in top view. Simplified body/terminal shapes, intended for placement and clearance review.
- `../pinbot-cm5.pretty/TI_DRB0008J.kicad_mod`: copied from installed KiCad 10 `Package_SON:VSON-8-1EP_3x3mm_P0.65mm_EP1.65x2.4mm_ThermalVias`, retaining pad geometry and adding the project-relative model reference. The footprint remains subject to the [KiCad library license](https://www.kicad.org/libraries/license/).
- Model transform: unit scale, zero rotation, zero offset. Verified by native KiCad 3D rendering on a scratch board; pin 1, body and pads align. Exposed pad number is 9.
- Thermal-via paste/mask strategy must be reviewed with the chosen assembler before fabrication.
