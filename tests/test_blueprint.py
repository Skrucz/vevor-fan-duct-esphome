"""Host test of the blueprints in ha/ (without Home Assistant).

uvx --with pyyaml --with jinja2 python tests/test_blueprint.py
"""
import ast
import math
import pathlib
from datetime import datetime, timedelta, timezone
from types import SimpleNamespace

import jinja2
import yaml

HA = pathlib.Path(__file__).resolve().parent.parent / "ha"
NOW = datetime(2026, 12, 29, 12, 0, tzinfo=timezone.utc)
CO2, CONTROL, SPEED = "sensor.co2", "switch.ha_control", "number.target_speed"


class Input(str):
    """The !input tag."""


class Loader(yaml.SafeLoader):
    pass


Loader.add_constructor("!input", lambda loader, node: Input(node.value))


def load(name):
    return yaml.load((HA / name).read_text(encoding="utf-8"), Loader=Loader)


def substitute(value, inputs):
    if isinstance(value, Input):
        return inputs[str(value)]
    if isinstance(value, dict):
        return {k: substitute(v, inputs) for k, v in value.items()}
    if isinstance(value, list):
        return [substitute(v, inputs) for v in value]
    return value


# Stubs of HA functions. In HA float/int without a default raise an error,
# while plain jinja2 silently returns 0, so we require a default.
_NO_DEFAULT = object()


def ha_float(value, default=_NO_DEFAULT):
    try:
        return float(value)
    except (TypeError, ValueError):
        if default is _NO_DEFAULT:
            raise
        return default


def ha_int(value, default=_NO_DEFAULT):
    try:
        return int(float(value))
    except (TypeError, ValueError):
        if default is _NO_DEFAULT:
            raise
        return default


def ha_is_number(value):
    try:
        return math.isfinite(float(value))
    except (TypeError, ValueError):
        return False


class States:
    """states('x.y') returns text, states['x.y'] a state object or None."""

    def __init__(self, entities):
        self.entities = entities

    def __call__(self, entity_id):
        state = self.entities.get(entity_id)
        return state.state if state else "unknown"

    def __getitem__(self, entity_id):
        return self.entities.get(entity_id)


def render(template, variables, entities=None):
    env = jinja2.Environment(undefined=jinja2.StrictUndefined)
    env.filters.update(float=ha_float, int=ha_int, is_number=ha_is_number)
    states = States(entities or {})
    env.globals.update(
        states=states,
        is_state=lambda e, s: states(e) == s,
        now=lambda: NOW,
    )
    text = env.from_string(template).render(variables).strip()
    # HA converts the template result to a native type
    try:
        return ast.literal_eval(text)
    except (ValueError, SyntaxError):
        return text


def defaults(blueprint):
    return {k: v["default"] for k, v in blueprint["blueprint"]["input"].items()
            if "default" in v}


def entity(state, minutes=0):
    return SimpleNamespace(state=str(state),
                           last_changed=NOW - timedelta(minutes=minutes))


def co2_vars(ppm, takeover="off", speed="5.0", minutes=0, **override):
    bp = load("vevor_co2.yaml")
    inputs = defaults(bp) | {"co2": CO2, "ha_control": CONTROL, "target_speed": SPEED} | override
    entities = {CONTROL: entity(takeover), SPEED: entity(speed)}
    if ppm is not None:
        entities[CO2] = entity(ppm, minutes)
    variables = {}
    # HA evaluates variables in order; each one sees only the earlier ones
    for name, value in substitute(bp["variables"], inputs).items():
        if isinstance(value, str) and ("{{" in value or "{%" in value):
            value = render(value, variables, entities)
        variables[name] = value
    return variables


def check(expected, ppm, **kw):
    got = co2_vars(ppm, **kw)["decision"]
    assert got == expected, f"decision({ppm}, {kw}) = {got!r}, expected {expected!r}"


def test_speed():
    for ppm, speed in [(700, 2), (800, 2), (1100, 6), (1400, 10), (2000, 10),
                       ("1100.4", 6), ("unavailable", 2)]:
        got = co2_vars(ppm)["wanted_speed"]
        assert got == speed and type(got) is int, f"speed({ppm}) = {got!r}"
    assert co2_vars(900, low_threshold=900, high_threshold=900)["wanted_speed"] == 2


def test_action():
    check("nothing", 790)
    check("turn_on", 800)
    check("set_speed", 760, takeover="on")
    assert co2_vars(760, takeover="on")["wanted_speed"] == 2
    check("set_speed", 750, takeover="on")
    check("turn_off", 740, takeover="on")
    # without a speed change there is nothing to set and no reason to wait 2 min
    check("nothing", 760, takeover="on", speed="2.0")
    check("set_speed", 1100, takeover="on", speed="unknown")
    # ESP unavailable: the switch is left alone
    check("nothing", 1200, takeover="unavailable")


def test_sensor_missing():
    for bad in ("unavailable", "unknown"):
        check("nothing", bad, takeover="on", minutes=0)
        check("nothing", bad, takeover="on", minutes=10)
        check("turn_off", bad, takeover="on", minutes=11)
        check("nothing", bad, takeover="off", minutes=11)
    check("turn_off", None, takeover="on")


def test_co2_actions():
    bp = load("vevor_co2.yaml")
    assert bp["blueprint"]["domain"] == "automation"
    assert bp["mode"] == "single"
    assert bp["blueprint"]["input"]["hysteresis"]["selector"]["number"]["min"] == 20
    assert bp["max_exceeded"] == "silent"
    assert bp["triggers"] == [{"trigger": "time_pattern", "minutes": "/1"}]
    branches = {}
    for branch in bp["actions"][0]["choose"]:
        (condition,) = branch["conditions"]
        for decision in ("turn_on", "set_speed", "turn_off", "nothing"):
            if render(condition["value_template"], {"decision": decision}) is True:
                branches[decision] = branch["sequence"]
    assert set(branches) == {"turn_on", "set_speed", "turn_off"}, branches.keys()

    on, wait, still_on, speed, delay = branches["turn_on"]
    assert on == {"action": "switch.turn_on",
                  "target": {"entity_id": Input("ha_control")}}
    assert wait["timeout"] == {"seconds": 10}
    assert wait["continue_on_timeout"] is False
    for template in (wait["wait_template"], still_on["value_template"]):
        for state in ("on", "off"):
            got = render(template, {"ha_control": CONTROL}, {CONTROL: entity(state)})
            assert got is (state == "on")
    for set_speed, pause in ((speed, delay), branches["set_speed"]):
        assert set_speed["action"] == "number.set_value"
        assert set_speed["target"] == {"entity_id": Input("target_speed")}
        assert render(set_speed["data"]["value"], {"wanted_speed": 6}) == 6
        assert pause == {"delay": {"minutes": 2}}
    assert branches["turn_off"] == [{"action": "switch.turn_off",
                                     "target": {"entity_id": Input("ha_control")}}]


def test_panel():
    bp = load("vevor_panel.yaml")
    assert bp["blueprint"]["domain"] == "automation"
    assert set(bp["blueprint"]["input"]) == {"panel_event", "notify"}
    (trigger,) = bp["triggers"]
    assert trigger["entity_id"] == Input("panel_event")
    assert trigger["not_from"] == ["unavailable"]
    assert trigger["not_to"] == ["unavailable", "unknown"]
    assert bp["actions"] == Input("notify")

    def passes(from_state, event_type):
        to_state = SimpleNamespace(attributes={"event_type": event_type})
        return render(bp["conditions"][0]["value_template"], {
            "trigger": SimpleNamespace(from_state=from_state, to_state=to_state)})

    assert passes(entity("unknown"), "changed") is True
    assert passes(entity("unknown"), "other") is False
    # restoring state after an HA restart is not a button press
    assert passes(None, "changed") is False


if __name__ == "__main__":
    for name, test in list(globals().items()):
        if name.startswith("test_"):
            test()
            print("OK", name)
