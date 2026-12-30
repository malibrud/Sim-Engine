class ModelError(Exception):
    """The model can't be loaded, or refuses what it was given."""


class RunError(ModelError):
    """A run failed. `run` has what it recorded until then."""

    def __init__(self, message, run):
        super().__init__(message)
        self.run = run


class ContractWarning(UserWarning):
    """A run went on to its end, but something the model promises did not hold."""
