C     ERFC_SCALED, the functions of half turns, OUT_OF_RANGE, kinds, SPLIT,
C     MAX and MIN of texts, TRANSFER, SIZEOF and DATA subscripts
      PROGRAM SCALAR
      CHARACTER*12 C
      CHARACTER*3 T
      CHARACTER*4 BIG
      PARAMETER (BIG = MAX('ab', 'abcd'),
     &           KC = SELECTED_CHAR_KIND('ascii'))
      PARAMETER (KL = SELECTED_LOGICAL_KIND(9), P = SINPI(0.5))
      DOUBLE PRECISION D
      INTEGER*8 K
      INTEGER IV(6), IW(3)
      LOGICAL L
      DATA (IV(MAX(J, 4)), J = 4, 6) /3*1/,
     &     (IV(MOD(J, 3) + 1), J = 0, 2) /2, 3, 4/,
     &     (IW(IABS(J)), J = -3, -1, 1) /7, 8, 9/
      PRINT *, BIG, KC, KL, P, IV, IW
      DO 10 I = -4, 6, 2
      D = I * 1.3D0
      X = I * 1.3
   10 PRINT *, ERFC_SCALED(D), ERFC_SCALED(X)
      D = 1D30
      X = 0.4
      PRINT *, ERFC_SCALED(D), ERFC_SCALED(X)
      PRINT *, SINPI(1.0), SINPI(0.25D0), COSPI(0.5), COSPI(-1D0)
      PRINT *, TANPI(0.25), TANPI(1.0), TANPI(-1.0), TANPI(2D0)
      PRINT *, ASINPI(1.0), ACOSPI(-1D0), ATANPI(-1.0),
     &         ATAN2PI(1.0, -1.0)
C     limits
      D = 127.9D0
      PRINT *, OUT_OF_RANGE(D, 1_1), OUT_OF_RANGE(D, 1_1, .TRUE.),
     &         OUT_OF_RANGE(-128.9D0, 1_1), OUT_OF_RANGE(-129D0, 1_1)
      X = 2.0**32
      PRINT *, OUT_OF_RANGE(X, 1), OUT_OF_RANGE(-X, 1),
     &         OUT_OF_RANGE(X, 1D0)
      K = 128
      D = 1D39
      PRINT *, OUT_OF_RANGE(K, 1_1), OUT_OF_RANGE(-K, 1_1),
     &         OUT_OF_RANGE(D, 1.0), OUT_OF_RANGE(-D, 1D0)
      DO 20 I = 1, 129, 32
   20 PRINT *, SELECTED_LOGICAL_KIND(I)
      C = 'iso_10646'
      PRINT *, SELECTED_CHAR_KIND(C), SELECTED_CHAR_KIND('Default '),
     &         SELECTED_CHAR_KIND('EBCDIC')
C     the words of a line, forwards and backwards
      C = 'to, be, or'
      I = 0
   30 J = I + 1
      CALL SPLIT(C, ' ,', I)
      IF (I .GT. J) PRINT *, C(J:I - 1), I
      IF (I .LE. LEN(C)) GO TO 30
      CALL SPLIT(STRING=C, SET=',', POS=I, BACK=.TRUE.)
      PRINT *, I
      CALL SPLIT(C, 'x', I, .TRUE.)
      PRINT *, I
C     the longest length
      T = 'xyz'
      PRINT *, '[', MAX(T, 'xyza'), '][', MIN(T, 'xyza', 'xyz '), ']'
      PRINT *, LEN(MAX(T, C)), MAX('a', 'B'), MIN('a', 'B')
      CALL TEXTS(T, C(1:5))
C     bytes
      PRINT *, TRANSFER('ABCD', 1), TRANSFER(1145258561, 'XXXX')
      I = 1145258561
      X = 781.035217
      T = 'EFG'
      PRINT *, TRANSFER(I, T), TRANSFER(X, BIG)
      K = TRANSFER(1145258561_8, K)
      PRINT *, K
      L = TRANSFER(1, .TRUE.)
      PRINT *, L, TRANSFER(TRANSFER((1.5, -2.0), 1D0), (0.0, 0.0))
      END
      SUBROUTINE TEXTS(A, B)
      CHARACTER*(*) A, B
      PRINT *, LEN(MAX(A, B)), MAX(A, B), '|', MIN(B, A), '|'
      PRINT *, SIZEOF(A), SIZEOF(B), SIZEOF(B(2:4))
      PRINT *, TRANSFER('ABCDEFGH', A), LEN(TRANSFER(1, B))
      END
