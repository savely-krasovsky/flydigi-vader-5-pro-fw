"""Find the step at which one image stops reacting to an event in the same tick."""

from machine import require

# An XInput tick after its delay, up to the end of the service.
TICK_STEPS = 4000, 9000


def last_step(reacts, low, high):
    """The last step in the range at which an event still has its effect.

    Each image reaches the same point of the program after a number of steps of
    its own, so look for the point instead of naming the step.
    """
    require(reacts(low) and not reacts(high), f"No boundary between steps {low} and {high}")
    while high - low > 1:
        middle = (low + high) // 2
        if reacts(middle):
            low = middle
        else:
            high = middle
    return low


def last_steps(reacts, low, high):
    """The last step in each of two images. The condition takes a step for each
    image and returns a result for each, so that one start serves both."""
    lows, highs = [low, low], [high, high]
    require(reacts(lows) == [True, True] and reacts(highs) == [False, False],
            f"No boundary between steps {low} and {high}")
    while any(end - start > 1 for start, end in zip(lows, highs)):
        middles = [(start + end) // 2 for start, end in zip(lows, highs)]
        for i, early in enumerate(reacts(middles)):
            (lows if early else highs)[i] = middles[i]
    return lows
