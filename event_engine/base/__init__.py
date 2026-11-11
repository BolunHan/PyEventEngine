import logging

from cbase.backports.telemetrics import ColoredFormatter, DuplicateWarningFilter, LOG_LEVEL, get_logger as _get_logger

LOG_LEVEL_EVENT = LOG_LEVEL - 5


def get_logger(**kwargs) -> logging.Logger:
    return _get_logger(name='EventEngine', level=kwargs.get('level', LOG_LEVEL), **kwargs)


LOGGER = get_logger()

__all__ = [
    'ColoredFormatter',
    'DuplicateWarningFilter',
    'LOG_LEVEL',
    'LOG_LEVEL_EVENT',
    'LOGGER',
    'get_logger',
]
