loads: int = 0
loads += 1
total: int = 10
items: list[str] = []
print("init core", loads, __name__)


class CoreError(Exception):
    pass


def nested(x: int) -> int:
    def add(v: int) -> int:
        return v + x
    return add(2)


def squares(n: int) -> list[int]:
    return [x * x for x in range(n)]


def fail() -> None:
    raise CoreError("core boom")
