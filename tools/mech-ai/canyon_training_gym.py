"""Typed ctypes bridge for a training match. Each handle owns one simulated match."""
import ctypes as ct
import os
from pathlib import Path

import numpy as np

F = ct.POINTER(ct.c_float)
I = ct.POINTER(ct.c_int)


def load_library(path):
    lib = ct.CDLL(str(Path(path).resolve(strict=True)))
    handle, string, integer = ct.c_void_p, ct.c_char_p, ct.c_int
    signatures = {
        'canyon_gym_obs_dim_v3': (integer, []),
        'canyon_gym_critic_dim_v3': (integer, []),
        'canyon_gym_actor_out_dim_v3': (integer, []),
        'canyon_gym_cont_dim_v3': (integer, []),
        'canyon_gym_disc_dims_v3': (integer, [I]),
        'canyon_gym_create_with_geometry': (handle, [string, string, ct.c_uint64]),
        'canyon_gym_has_survey_v3': (integer, [handle]),
        'canyon_gym_destroy': (None, [handle]),
        'canyon_gym_reset_v3': (integer, [handle, integer, integer, F, integer]),
        'canyon_gym_step_v3': (integer, [handle, F, I, F, F, I, integer]),
        'canyon_gym_critic_inputs_v3': (integer, [handle, F, I, integer]),
        'canyon_policy_load': (handle, [string]),
        'canyon_policy_destroy': (None, [handle]),
        'canyon_policy_forward': (integer, [handle, integer, F, F, F, F, I, F]),
        'canyon_gym_teacher_actions_v3': (integer, [handle, integer, F, I, integer]),
    }
    optional = {
        'canyon_gym_token_count': (integer, []),
        'canyon_gym_token_dim': (integer, []),
        'canyon_gym_tokens_v1': (integer, [handle, F, ct.POINTER(ct.c_ubyte), integer]),
    }
    for name, (result, args) in optional.items():
        if hasattr(lib, name):
            signatures[name] = (result, args)
    for name, (result, args) in signatures.items():
        fn = getattr(lib, name)
        fn.restype, fn.argtypes = result, args
    heads = (ct.c_int * 3)()
    dimensions = (lib.canyon_gym_obs_dim_v3(), lib.canyon_gym_critic_dim_v3(),
                  lib.canyon_gym_actor_out_dim_v3(), lib.canyon_gym_cont_dim_v3())
    if dimensions != (99, 115, 16, 4) or lib.canyon_gym_disc_dims_v3(heads) != 3 or list(heads) != [4, 3, 5]:
        raise ValueError('Incompatible Canyon observation or action layout')
    return lib


class Gym:
    def __init__(self, lib, assets, seed, size, close):
        self.lib, self.size, self.close_start = lib, size, close
        self.seats = 2 * size
        map_path = (assets / 'canyon_tactical_map.bin').resolve(strict=True)
        geometry_path = (assets / 'canyon_geometry.bin').resolve(strict=True)
        self.handle = lib.canyon_gym_create_with_geometry(os.fsencode(map_path), os.fsencode(geometry_path), seed)
        if not self.handle:
            raise ValueError('Canyon failed to create the match')
        if lib.canyon_gym_has_survey_v3(self.handle) != 1:
            lib.canyon_gym_destroy(self.handle)
            self.handle = None
            raise ValueError(f'Canyon failed to load surveyed terrain from {map_path}')

    def __enter__(self):
        try:
            self.reset()
        except BaseException:
            self.__exit__(None, None, None)
            raise
        return self

    def __exit__(self, *_):
        self.lib.canyon_gym_destroy(self.handle)
        self.handle = None

    def reset(self):
        rc = self.lib.canyon_gym_reset_v3(self.handle, self.size, self.close_start, None, self.seats)
        if rc != 0:
            raise RuntimeError('Canyon reset failed')
        self._state = None
        self._tokens = None
        self.close_start = not self.close_start

    def state(self):
        if self._state is None:
            ctx = np.empty((self.seats, 115), np.float32)
            alive = np.empty(self.seats, np.int32)
            rc = self.lib.canyon_gym_critic_inputs_v3(self.handle, ctx.ctypes.data_as(F),
                                                       alive.ctypes.data_as(I), self.seats)
            if rc != self.seats:
                raise RuntimeError('Invalid native critic snapshot')
            self._state = ctx, alive
        return self._state

    def step(self, actions):
        if actions.shape != (self.seats, 7):
            raise ValueError('Expected one hybrid action per seat')
        cont = np.ascontiguousarray(actions[:, :4], dtype=np.float32)
        disc = np.ascontiguousarray(actions[:, 4:], dtype=np.int32)
        reward = np.empty(self.seats, np.float32)
        winner = ct.c_int()
        rc = self.lib.canyon_gym_step_v3(self.handle, cont.ctypes.data_as(F), disc.ctypes.data_as(I),
                                         None, reward.ctypes.data_as(F), ct.byref(winner), self.seats)
        if rc < 0:
            raise RuntimeError('Canyon step failed')
        self._state = None
        self._tokens = None
        return reward, bool(rc), winner.value

    def tokens(self):
        """Token observations (CanyonTokenObservation.h): (seats, count, dim) floats and a (seats, count) mask."""
        if getattr(self, '_tokens', None) is None:
            count, dim = self.lib.canyon_gym_token_count(), self.lib.canyon_gym_token_dim()
            tok = np.empty((self.seats, count, dim), np.float32)
            mask = np.empty((self.seats, count), np.uint8)
            rc = self.lib.canyon_gym_tokens_v1(self.handle, tok.ctypes.data_as(F),
                                               mask.ctypes.data_as(ct.POINTER(ct.c_ubyte)), self.seats)
            if rc != self.seats:
                raise RuntimeError('Invalid native token snapshot')
            self._tokens = tok, mask
        return self._tokens

    def teacher_actions(self):
        """The v1 scripted teacher's hybrid action for every seat, as (seats, 7)."""
        cont = np.empty((self.seats, 4), np.float32)
        disc = np.empty((self.seats, 3), np.int32)
        rc = self.lib.canyon_gym_teacher_actions_v3(self.handle, 1, cont.ctypes.data_as(F), disc.ctypes.data_as(I), self.seats)
        if rc != self.seats:
            raise RuntimeError('Invalid teacher actions')
        return np.concatenate([cont, disc.astype(np.float32)], 1)
