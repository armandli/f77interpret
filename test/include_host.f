C     Host program for resource/interface_1.f, an include fragment (an
C     INTERFACE block without END): f77interpret -I resource include_host.f
      PROGRAM HOST
      INCLUDE 'interface_1.f'
      INTEGER K
      K = DOC(3) + 1
      PRINT *, K
      END
