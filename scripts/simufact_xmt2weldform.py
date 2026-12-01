#!/usr/bin/env python3
"""Convert Simufact XMT materials to WeldForm JSON or a material catalog."""

import argparse
from bisect import bisect_left
import json
import math
import sys
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path


# Simufact XMT order differs from WeldForm's internal JSON order.
XMT_TO_WELDFORM_ORDER = (2, 3, 0, 1, 6, 7, 4, 5)

STRESS_UNITS = {"Pa": 1.0, "N/m²": 1.0, "MPa": 1e6, "N/mm²": 1e6, "GPa": 1e9}
PROPERTIES = (
    ("density0", "density", {"kg/m³": 1.0, "g/cm³": 1000.0}, True),
    ("youngsModulus", "youngs_modulus", STRESS_UNITS, True),
    ("poissonsRatio", "transverse_contraction", {"-": 1.0}, True),
    ("yieldStress0", "yield_strength", STRESS_UNITS, False),
    ("thermalHeatCap", "specific_heat_capacity",
     {"J/(kg·K)": 1.0, "kJ/(kg·K)": 1000.0, "mm²/(s²·°C)": 1e-6}, False),
    ("thermalCond", "thermal_conductivity",
     {"J/(m·s·K)": 1.0, "W/(m·K)": 1.0, "N/(s·K)": 1.0}, False),
    ("thermalExp", "thermal_expansion", {"1/K": 1.0, "1/°C": 1.0}, False),
)


def finite_number(text):
    value = float(text)
    if not math.isfinite(value):
        raise ValueError(f"Expected a finite number, found {text!r}")
    return value


def scaled_value(value, scale):
    result = value * scale
    if not math.isfinite(result):
        raise ValueError("Unit conversion produced a non-finite value")
    return result


def child_text(element, name, *, required=True, default=None):
    child = element.find(name)
    if child is None or child.text is None:
        if required:
            raise ValueError(f"Missing required .xmt element <{name}>")
        return default
    try:
        return finite_number(child.text.strip())
    except ValueError as exc:
        raise ValueError(f"Invalid numeric value in <{name}>: {child.text!r}") from exc


def gmt_parameters(equation):
    xmt_params = [child_text(equation, f"flowcurve_parameter_{i:02d}") for i in range(1, 9)]
    # XMT uses [C1, C2, n1, n2, I1, I2, m1, m2]; WeldForm stores
    # [n1, n2, C1, C2, m1, m2, I1, I2]. XMT stress is in MPa, WeldForm in Pa.
    xmt_params[0] = scaled_value(xmt_params[0], 1e6)
    return [xmt_params[index] for index in XMT_TO_WELDFORM_ORDER]


def convert(input_path):
    root = ET.parse(input_path).getroot()
    equations = root.findall("./flow_curves_plasticity_approach/equations/equation")
    if len(equations) != 1 or equations[0].findtext("plasticity_model") != "6":
        raise ValueError("Single-file output requires one GMT equation. Use --catalog for other supported XMTs.")
    flow = gmt_catalog_flow(equations[0])

    material = {
        "type": flow["type"],
        "const": flow["const"],
        **{key: scalar_property(root, field, scales) for key, field, scales, _ in PROPERTIES[:4]},
        "strRange": flow["strRange"],
        "strdotRange": flow["strdotRange"],
        "tempRange": flow["tempRange"],
    }
    for key, field, scales, _ in PROPERTIES[4:]:
        if root.findtext(field):
            material[key] = scalar_property(root, field, scales)

    return {"Materials": [material]}


def unit_scale(unit, scales):
    if unit not in scales:
        raise ValueError(f"Unsupported unit {unit!r}")
    return scales[unit]


def scalar_property(root, field, scales):
    value = child_text(root, field)
    return scaled_value(value, unit_scale(root.find(field).get("unit_symbol"), scales))


def celsius(value, unit):
    if unit == "K":
        return value - 273.15
    if unit == "°C":
        return value
    raise ValueError(f"Unsupported temperature unit {unit!r}")


def read_data_table(table):
    """Read two numeric columns in the order declared by their usage."""
    columns = table.findall("columndata")
    if len(columns) != 2 or [c.get("usage") for c in columns] != ["1", "2"]:
        raise ValueError("Expected two ordered numeric columns in sfDataTable")
    points = []
    for row in table.findall("row"):
        fields = (row.text or "").split(";")
        if len(fields) != 2:
            raise ValueError("Expected two values in sfDataTable row")
        points.append(tuple(finite_number(value) for value in fields))
    if not points:
        raise ValueError("Empty sfDataTable")
    return [column.get("unit_symbol") for column in columns], points


def property_at_temperature(table, scales, reference_temperature):
    (temperature_unit, value_unit), points = read_data_table(table)
    scale = unit_scale(value_unit, scales)
    points = sorted((celsius(t, temperature_unit), scaled_value(value, scale)) for t, value in points)
    temperatures = [t for t, _ in points]
    if len(set(temperatures)) != len(temperatures):
        raise ValueError("Duplicate temperatures in property table")
    index = bisect_left(temperatures, reference_temperature)
    if index == 0 or index == len(points):
        selected, value = points[min(index, len(points) - 1)]
        return value, selected != reference_temperature
    t0, v0 = points[index - 1]
    t1, v1 = points[index]
    weight = (reference_temperature - t0) / (t1 - t0)
    value = v0 * (1 - weight) + v1 * weight
    if not math.isfinite(value):
        raise ValueError("Property interpolation produced a non-finite value")
    return value, False


def material_properties(root, reference_temperature):
    result = {}
    notes = []
    for output, field, scales, required in PROPERTIES:
        scalar = root.find(field)
        table = root.find(f"{field}_table/sfDataTable")
        use_table = table is not None and (
            scalar is None or root.findtext(f"{field}_user_selection_datatype") == "1"
        )
        if use_table:
            if reference_temperature is not None:
                try:
                    result[output], clamped = property_at_temperature(table, scales, reference_temperature)
                except ValueError as exc:
                    raise ValueError(f"{field}: {exc}") from exc
                suffix = ", table endpoint" if clamped else ""
                notes.append(f"{field} at {reference_temperature:g} °C{suffix}")
                continue
            if scalar is None:
                if required:
                    raise ValueError(f"{field} needs a scalar value or --reference-temperature")
                notes.append(f"{field} table omitted")
                continue
            notes.append(f"{field} uses the XMT scalar fallback")
        if scalar is not None:
            try:
                result[output] = scalar_property(root, field, scales)
            except ValueError as exc:
                raise ValueError(f"{field}: {exc}") from exc
        elif required:
            raise ValueError(f"Missing required property {field}")

    if result["density0"] <= 0 or result["youngsModulus"] <= 0 or not -1 < result["poissonsRatio"] < 0.5:
        raise ValueError("Invalid density, Young's modulus or Poisson's ratio")
    if "yieldStress0" not in result:
        result["yieldStress0"] = 0.0
        notes.append("no XMT scalar yield stress (0 placeholder)")
    return result, notes


def validated_range(low, high, label):
    if low > high:
        raise ValueError(f"Inverted {label} range")
    return [low, high]


def gmt_catalog_flow(equation):
    if any(child_text(equation, f"flowcurve_parameter_{i:02d}", required=False, default=0.0)
           for i in range(9, 17)):
        raise ValueError("GMT uses nonzero coefficients beyond the eight WeldForm coefficients")
    constants = gmt_parameters(equation)
    if constants[2] <= 0.0:
        raise ValueError("GMT requires positive C1")
    flow = {"type": "GMT", "const": constants}
    for key, field, unit in (("strRange", "effective_plastic_strain", "-"),
                             ("strdotRange", "strain_rate", "1/s"),
                             ("tempRange", "temperature", "°C")):
        bounds = [f"{bound}_{field}" for bound in ("min", "max")]
        low, high = (child_text(equation, bound) for bound in bounds)
        if any(equation.find(bound).get("unit_symbol") != unit for bound in bounds):
            raise ValueError(f"Expected GMT {field} in {unit}")
        if key != "tempRange" and low <= 0:
            raise ValueError(f"GMT requires positive {field} bounds")
        flow[key] = validated_range(low, high, field)
    return flow


def tabulated_catalog_flow(approach):
    if approach.findtext("usePeakTemperatures") == "true":
        raise ValueError("Flow tables indexed by peak temperature are unsupported")
    curves = {}
    strain_grid = None
    for curve in approach.findall("flow_curve_table"):
        temperature = child_text(curve, "fc_temperature")
        temperature = celsius(temperature, curve.find("fc_temperature").get("unit_symbol"))
        rate = child_text(curve, "fc_strainrate")
        if rate <= 0 or curve.find("fc_strainrate").get("unit_symbol") != "1/s":
            raise ValueError("Expected a positive strain rate in 1/s")
        table = curve.find("sfDataTable")
        if table is None:
            raise ValueError("Missing flow curve sfDataTable")
        (strain_unit, stress_unit), points = read_data_table(table)
        points.sort()
        strains = [strain for strain, _ in points]
        stress_scale = unit_scale(stress_unit, STRESS_UNITS)
        stresses = [scaled_value(stress, stress_scale) for _, stress in points]
        if strain_unit != "-" or strains[0] < 0 or len(set(strains)) != len(strains) or min(stresses) < 0:
            raise ValueError("Invalid flow curve strains or stresses")
        if strain_grid is not None and strains != strain_grid:
            raise ValueError("Flow curves do not share an identical strain grid")
        if (temperature, rate) in curves:
            raise ValueError("Duplicate flow curve temperature and strain rate")
        strain_grid = strains
        curves[temperature, rate] = stresses
    if not curves:
        raise ValueError("No flow curves in the table approach")
    temperatures = sorted({t for t, _ in curves})
    rates = sorted({r for _, r in curves})
    if len(curves) != len(temperatures) * len(rates):
        raise ValueError("Incomplete flow curve temperature/rate grid")
    return {
        "type": "Tabulated",
        "strRange": [strain_grid[0], strain_grid[-1]],
        "strdotRange": [rates[0], rates[-1]],
        "tempRange": [temperatures[0], temperatures[-1]],
        "flowStressTable": {
            "strainGrid": strain_grid,
            "strainRateGrid": rates,
            "temperatureGrid": temperatures,
            "stressValues": [stress for t in temperatures for r in rates for stress in curves[t, r]],
        },
    }


def catalog_entries(input_path, reference_temperature):
    root = ET.parse(input_path).getroot()
    if root.tag != "sfMaterialData":
        raise ValueError(f"Unsupported XMT root {root.tag!r}")
    name = (root.findtext("name") or input_path.stem).strip() or input_path.stem
    grade = (root.findtext("norm") or root.findtext("aisi_norm") or root.findtext("jis_norm") or "").strip()
    source = (root.findtext("source") or "Simufact XMT").strip()
    approach = root.findtext("flow_curves_used_approach")
    model = root.findtext("flow_curves_plasticity_approach/plasticity_model")
    explicit_elastic_tool = (
        root.findtext("is_toolsteel") in {"true", "1"}
        and "purely elastic" in (root.findtext("comment") or "").lower()
    )
    if explicit_elastic_tool and (approach is None or (approach == "2" and model == "0")):
        flows = [{"type": "Elastic"}]
    elif approach == "2":
        equations = root.findall("flow_curves_plasticity_approach/equations/equation")
        if not equations or model != "6" or any(eq.findtext("plasticity_model") != "6" for eq in equations):
            raise ValueError(f"Unsupported XMT plasticity model {model!r}")
        flows = [gmt_catalog_flow(eq) for eq in equations]
    elif approach == "0":
        table = root.find("flow_curves_table_approach")
        if table is None:
            raise ValueError("Missing flow curve table approach")
        flows = [tabulated_catalog_flow(table)]
    else:
        raise ValueError(f"Unsupported XMT flow curve approach {approach!r}")
    properties, notes = material_properties(root, reference_temperature)
    source = "; ".join((f"{source} ({input_path.name})", *notes))
    entries = []
    for index, flow in enumerate(flows, 1):
        entry_name = name
        if len(flows) > 1:
            low, high = flow["tempRange"]
            entry_name = f"{name} (GMT {index}, {low:g} to {high:g} °C)"
        entries.append({"name": entry_name, "grade": grade, "source": source, **properties, **flow})
    return entries


def write_json(output, payload, indent):
    # Complete serialization before replacing a previously generated catalog.
    temporary_path = None
    try:
        with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=output.parent,
                                         prefix=f".{output.name}.", delete=False) as handle:
            temporary_path = Path(handle.name)
            json.dump(payload, handle, indent=indent, ensure_ascii=False, allow_nan=False)
            handle.write("\n")
        temporary_path.replace(output)
    finally:
        if temporary_path is not None:
            temporary_path.unlink(missing_ok=True)


def catalog_files(inputs):
    files = {}
    for path in inputs:
        if path.is_dir():
            children = sorted((p for p in path.iterdir() if p.is_file() and p.suffix.lower() == ".xmt"),
                              key=lambda p: (p.name.casefold(), p.name))
            if not children:
                raise ValueError(f"No XMT files found in {path}")
        else:
            if path.suffix.lower() != ".xmt":
                raise ValueError(f"Expected an XMT file or a directory: {path}")
            children = [path]
        for child in children:
            files.setdefault(child.resolve(), child)
    return list(files.values())


def convert_catalog(args):
    paths = catalog_files(args.input)
    entries = []
    failures = 0
    for path in paths:
        try:
            entries.extend(catalog_entries(path, args.reference_temperature))
        except (OSError, ET.ParseError, ValueError) as exc:
            failures += 1
            print(f"SKIP {path}: {exc}", file=sys.stderr)
    if (failures and not args.skip_unsupported) or not entries:
        raise ValueError(f"{failures} of {len(paths)} files skipped. Catalog was not written.")
    write_json(args.output, entries, args.indent)
    print(f"Wrote {len(entries)} catalog entries from {len(paths) - failures} of {len(paths)} files to {args.output}")


def main(argv=None):
    parser = argparse.ArgumentParser(description="Convert Simufact XMT materials to WeldForm JSON.")
    parser.add_argument("input", nargs="+", type=Path, help="Input XMT file(s) or catalog directories")
    parser.add_argument("-o", "--output", type=Path, help="Output JSON path (default: <input>.json)")
    parser.add_argument("--indent", type=int, default=2, help="JSON indentation (default: 2)")
    parser.add_argument("--catalog", action="store_true",
                        help="Write a catalog array from files and/or directory contents")
    parser.add_argument("--skip-unsupported", action="store_true",
                        help="Write a partial catalog and report each skipped file")
    parser.add_argument("--reference-temperature", type=finite_number, metavar="CELSIUS",
                        help="Reduce temperature-dependent scalar properties to this temperature")
    args = parser.parse_args(argv)
    if args.catalog and args.output is None:
        parser.error("--catalog requires --output")
    if not args.catalog and (len(args.input) != 1 or args.skip_unsupported or args.reference_temperature is not None):
        parser.error("Multiple inputs, --skip-unsupported and --reference-temperature require --catalog")
    try:
        if args.catalog:
            convert_catalog(args)
        else:
            input_path = args.input[0]
            output = args.output if args.output is not None else input_path.with_suffix(".json")
            write_json(output, convert(input_path), args.indent)
            print(f"Wrote {output}")
    except (OSError, ET.ParseError, ValueError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
