import modules_core as core
from modules_core import total as core_total, nested

__all__: list[str] = ["mid_value", "mid_answer", "core_total"]
mid_answer: int = 42
print("init mid", core.loads, core_total, __name__)
core.total = 32
core.items.append("mid")


def mid_value() -> int:
    return nested(5) + core.total + core.loads
