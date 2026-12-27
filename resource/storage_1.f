C     STORAGE: COMMON with other names in each unit, BLOCK DATA,
C     EQUIVALENCE, DATA, SAVE and INCLUDE
      PROGRAM STORE
      INCLUDE 'storage_1.inc'
      INTEGER I, WORDS(2), TABLE(3, 3), DIAG(3), NEXTID
      REAL*8 VALUE
      CHARACTER*8 STAMP, YEAR*4, MONTH*2, DAY*2
      EQUIVALENCE (VALUE, WORDS), (TABLE(1, 1), DIAG(1))
      EQUIVALENCE (STAMP(1:4), YEAR), (STAMP(5:6), MONTH),
     &            (STAMP(7:8), DAY)
      DATA ((TABLE(I, J), I = 1, 3), J = 1, 3) /9*0/
      PRINT *, 'BLOCK DATA', WIDTH, HEIGHT, ' ', LABEL
      CALL SCALE(3)
      PRINT *, 'CHANGED   ', WIDTH, HEIGHT
C     one place seen as two types
      VALUE = 1D0
      PRINT 10, WORDS(2), WORDS(1)
10    FORMAT (1X, 'BITS OF 1D0 ', 2Z9.8)
C     the parts of a text have names
      STAMP = '19780403'
      MONTH = '12'
      PRINT *, 'DATE      ', DAY, '.', MONTH, '.', YEAR, ' ', STAMP
      DIAG(2) = 5
      PRINT *, 'SHARED    ', TABLE(2, 1), TABLE(2, 2)
      PRINT *, 'SAVED     ', NEXTID(), NEXTID() * 10
      END
C     the same storage with an array instead of two variables
      SUBROUTINE SCALE(K)
      INTEGER K, SIDES(2), I
      CHARACTER*10 TEXT
      COMMON /SHAPE/ SIDES
      COMMON /NAMES/ TEXT
      DO 10 I = 1, 2
10      SIDES(I) = K * SIDES(I)
      END
C     counts its calls: SAVE keeps LAST from call to call
      INTEGER FUNCTION NEXTID()
      INTEGER LAST
      SAVE LAST
      DATA LAST /100/
      LAST = LAST + 1
      NEXTID = LAST
      END
      BLOCK DATA INIT
      INCLUDE 'storage_1.inc'
      DATA WIDTH, HEIGHT /4, 5/, LABEL /'RECTANGLE'/
      END
