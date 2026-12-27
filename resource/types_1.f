C     TYPES AND CONSTANTS: every data type, IMPLICIT, PARAMETER, the
C     forms of constants, and conversion by assignment
      PROGRAM TYPES
      IMPLICIT INTEGER (I-N), DOUBLE PRECISION (D), LOGICAL (Q)
      INTEGER*1 I1
      INTEGER*2 I2
      INTEGER*4 I4
      INTEGER*8 I8
      REAL R
      REAL*8 R8
      COMPLEX C
      COMPLEX*16 Z
      LOGICAL*1 L1
      CHARACTER LETTER, WORD*5, NAME*(8)
      REAL PI, TWOPI
      INTEGER LIMIT
      CHARACTER*(*) TITLE
      PARAMETER (PI = 3.14159265, TWOPI = 2*PI, LIMIT = 2**10 - 1)
      PARAMETER (TITLE = 'IT''S A CONSTANT')
      DATA K2 /B'1010'/
      I1 = 127
      I2 = -32767
      I4 = 2147483647
      I8 = 9223372036854775807_8
      PRINT *, 'INTEGER ', I1, I2, I4, I8
      R = 1.5E-3
      R8 = 1.234567890123D+100
      DVALUE = 1D0/3D0
      PRINT *, 'REAL    ', R, .5, 2., 1E10
      PRINT *, 'DOUBLE  ', R8, DVALUE
      C = (1.0, -2.5)
      Z = (1D0, 2D0) * C
      PRINT *, 'COMPLEX ', C, Z
      QYES = .TRUE.
      L1 = .NOT. QYES
      PRINT *, 'LOGICAL ', QYES, L1
C     short values are padded with blanks, long ones are cut
      LETTER = 'XYZ'
      WORD = 'AB'
      NAME = 'LONGER THAN EIGHT'
      PRINT *, 'TEXT    [', LETTER, '] [', WORD, '] [', NAME, ']'
      PRINT *, 'PARAM   ', PI, TWOPI, LIMIT, ' ', TITLE
C     conversion by assignment truncates towards zero
      I = 2.99
      J = -2.99
      K = (7.9, 100.0)
      R = 7/2
      PRINT *, 'CONVERT ', I, J, K, R, 7/2.0
C     constants in other bases, an extension
      I = INT(Z'FF')
      J = INT(O'777')
      PRINT *, 'BASES   ', I, J, K2
      END
