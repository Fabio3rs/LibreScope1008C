# X–Y Mode and Lissajous Figures (G23)

## 1. Overview and Requirements

The task **G23** delivers the full subsystem of **X–Y mode** on LibreScope1008C, providing strict parity in relation to the X–Y mode of the original Hantek software (`Scope.exe`) and introducing advanced phase analysis and time compensation multiplexing capabilities.

The central requirements met include:
1. **Flexible Font Selection:** Allows you to map any physical or replay channel ($CH_1 \dots CH_8$) to the horizontal axis X and any channel to the vertical axis Y.
2. **Dimensional Preservation:** X and Y axes fully retain their original physical units (e.g. V vs V for classical phase analysis; V vs A for voltage-current curves of components and transducers).
3. **Identification and Geometry of Lissajous:**
   - **Reta to $+45^\circ$:**Identical signals in phase ($\Delta\phi = 0^\circ$).
   - **Reta to $-45^\circ$:**Phasal opposing signals ($\Delta\phi = 180^\circ$ or $\pi$).
   - **Circle:** Quadrature signals ($\Delta\phi = 90^\circ$ ou $\pi/2$) with equal amplitudes ($x^2 + y^2 = R^2$).
   - **Ellipse:** Signs with arbitrary lag or unequal amplitudes.
4. **Analytical Delaying Estimate ($\Delta\phi$):** Algorithm based on the depolarized Pearson correlation coefficient ($\rho_{XY} = \cos\Delta\phi$), providing stable and continuous phase angle estimation ($0^\circ$ a $180^\circ$) immune to zero transition noises.
5. **Treatment of Gaps and Discontinuities:** When invalid samples (`NaN`) or write gaps occur in X or Y, the generated point is marked as discontinued (`valid = false`), preventing the renderer from tracing spurious segments across the screen.
6. **ADC Multiplexation Compensation (Deskew):**Fine Time Adjustment (`xyDeskewSeconds`) to cancel the sequential delay inherent to the A/D multiplexed Hintek 1008C hardware converter.
7. **Reactive QML integration:** observable properties in `OscilloscopeController` (`xyModeEnabled`, `xyChannelX`, `xyChannelY`, `xyDeskewSeconds`, `xyEstimatedPhaseDeg`, `xyPhaseValid`, `xyUnitX`, `xyUnitY`, `xyValid`), `getXyPoints()` and `resetXyPlot()` slot.

---

## 2. Lyssajous geometry and parametric Phase Estimation

For sinoid harmonic signals:
$$x(t) = X_{\text{max}} \sin(\omega t), \quad y(t) = Y_{\text{max}} \sin(\omega t + \Delta\phi)$$

Removing continuous components (DC offsets) $\tilde{x}_i = x_i - \mu_X$ and $\tilde{y}_i = y_i - \mu_Y$, normalized covariance corresponds analytically to the cosine of lag:
$$\rho_{XY} = \frac{\sum_{i=0}^{N-1} \tilde{x}_i \tilde{y}_i}{\sqrt{\sum_{i=0}^{N-1} \tilde{x}_i^2 \sum_{i=0}^{N-1} \tilde{y}_i^2}} = \cos(\Delta\phi)$$

The lag in degrees is extracted in a closed form:
$$\Delta\phi = \arccos(\text{clamp}(\rho_{XY}, -1.0, 1.0)) \times \frac{180^\circ}{\pi}$$

This method overcomes the simple search for zero crossings ($Y_0 / Y_{\text{max}}$), as it integrates all buffer samples and rejects high frequency thermal noise by quadratic mean.

---

## 3. ADC Multiplexation Delay Compensation (Deskew)

In the A/D converter of the Hantek 1008C microcontroller, analog inputs are switched sequentially. Between adjacent channels, there is a hardware delay:
$$\Delta t_{\text{skew}} = \frac{1}{f_{\text{agregada}}}$$

In X-Y mode, this small delay introduces an apparent spurious lag at high frequencies. The
`XyProcessor::compute` processor provides continuous time interpolation:
$$t_Y = t_X - \text{deskew\_seconds}$$
$$y_{\text{interpolado}}(t_X) = (1 - \alpha) \cdot y[j] + \alpha \cdot y[j+1]$$

When `deskew_seconds` is set to nominal interchannel delay, the spuria multiplexation lag is mathematically cancelled.

---

## 4. Automatic Test Suite (`test_xy_plot.cpp`)

The suite covers 9 deterministic scenarios:
1. `test_xy_in_phase_line`: Straight to $+45^\circ$ for phased signals ($\Delta\phi = 0.0^\circ$).
2. `test_xy_anti_phase_line`: Straight to $-45^\circ$ for phase opposed signals ($\Delta\phi = 180.0^\circ$).
3. `test_xy_quadrature_circle`: Perfect circle with constant radius and phase estimation in $\Delta\phi = 90.0^\circ$.
4. `test_xy_quadrature_ellipse_different_amplitudes`: Ellipse in square with unequal semi-axis.
5. `test_xy_intermediate_phase_lissajous`: Ellipse tilted with $45.0^\circ$ lag.
6. `test_xy_gap_and_discontinuity_handling`: Validation of trace interruption without connecting false lines through gaps.
7. `test_xy_multiplexing_deskew_compensation`: Demonstration of decommissioning of interchannel sampling delay by sketch.
8. `test_xy_heterogeneous_physical_units`: Preserving heterogeneous physical quantities (Volts vs Ampers for V-I curves).
9. `test_oscilloscope_controller_xy_integration`: End-to-end integration with `OscilloscopeController` and QML methods.
