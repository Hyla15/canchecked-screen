#pragma once

#include <vector>

#include "gauge_design.h"

// The designs with more than one value, for the functions of gauge_design.h that have the same names
// for all of them (dialShapes(), valueShapes(), plateTexts(), meterTravel()).

namespace dash {

void partsDial(const GaugeGeometry& g, const GaugeLook& look, const LookColors& c, const std::vector<GaugeValue>& values,
               std::vector<GaugeShape>& out);
void partsMoving(const GaugeGeometry& g, const GaugeLook& look, const LookColors& c, const std::vector<GaugeValue>& values,
                 const ValueShapeColors& vc, std::vector<GaugeShape>& out);
std::vector<GaugeText> partTexts(const GaugeGeometry& g, const GaugeLook& look);
float partTravel(const GaugeGeometry& g, const GaugeLook& look, size_t index);

}  // namespace dash
