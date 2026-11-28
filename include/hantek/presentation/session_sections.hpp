#pragma once
// Session document sections owned by the presentation components: each pair
// copies one component's state into a SessionDocument and back. The
// controller saves and restores its own sections (acquisition, trigger,
// channels) and calls these for the rest.
#include "hantek/storage/session_document.hpp"

namespace hantek::generator { class PatternEditor; }

namespace hantek::presentation {

class SpectrumEngine;
class MathEngine;
class XyEngine;
class CursorEngine;
class ReferenceChannel;
class GeneratorOutput;
class InterfacePreferences;

// FFT, MATH, X-Y and cursors.
void save_analysis(const SpectrumEngine& spectrum, const MathEngine& math, const XyEngine& xy,
                   const CursorEngine& cursors, storage::SessionDocument& doc);
void restore_analysis(const storage::SessionDocument& doc, SpectrumEngine& spectrum, MathEngine& math, XyEngine& xy,
                      CursorEngine& cursors);
// REF: the trace with its samples; restored statistics are recomputed.
void save_reference(const ReferenceChannel& reference, storage::SessionDocument& doc);
void restore_reference(const storage::SessionDocument& doc, ReferenceChannel& reference);
// Digital generator: the pattern and whether it was configured. A session is
// always saved with the output stopped.
void save_generator(const GeneratorOutput& generator, storage::SessionDocument& doc);
void restore_generator_pattern(const storage::SessionDocument& doc, generator::PatternEditor& editor);
// Theme, grid, panels and language.
void save_preferences(const InterfacePreferences& preferences, storage::SessionDocument& doc);
void restore_preferences(const storage::SessionDocument& doc, InterfacePreferences& preferences);

} // namespace hantek::presentation
