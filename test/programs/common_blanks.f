C     Bytes of a block that some units see as CHARACTER and others as
C     numbers: zeros given by DATA, strings given a value in part
      COMMON /BUF/ TEXT
      CHARACTER*8 TEXT
      COMMON /ZERO/ C, K
      CHARACTER*4 C
      COMMON /PART/ P, L, E(4), M
      CHARACTER*4 P, E
      DATA P(1:1) /'A'/, (E(I)(2:2), I = 1, 4, 2) /2*'B'/
      DATA E(4)(3:2) /'C'/
      CALL SHOW(TEXT)
      PRINT *, C .EQ. '    ', K
      IF (P .EQ. 'A') PRINT *, 'BLANK PADDED'
      CALL PARTS
      CALL MIXED
      END
      SUBROUTINE SHOW(N)
      INTEGER N(2)
      PRINT *, N
      END
      SUBROUTINE PARTS
      COMMON /PART/ I(7)
      PRINT *, I
      END
      SUBROUTINE MIXED
      COMMON /MANY/ T(5)
      CHARACTER*4 T
      CALL NUMBER(T)
      END
      SUBROUTINE NUMBER(N)
      INTEGER N(5)
      PRINT *, N
      END
C     not called, so its variables do not count
      BLOCK DATA
      COMMON /BUF/ N(2)
      COMMON /ZERO/ I, K
      COMMON /MANY/ J(5)
      DATA N /0, 5/, I /0/, K /3/
      DATA (J(I), I = 1, 5, 2) /3*0/, J(2), J(4) /1, 0/
      END
