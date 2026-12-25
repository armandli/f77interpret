C     Dates and times; none of the output depends on the clock or the zone
      PROGRAM DATES
      INTEGER V(9), D(3), T(3), VALUES(8), W(8)
      CHARACTER*30 FFDATE, FCTIME
      INTEGER*8 K, WIDE(8)
      CHARACTER*30 C
      CHARACTER*24 F
      CHARACTER*8 DAY
      CHARACTER*10 TIM
      CHARACTER*5 ZONE
      CALL GMTIME(0, V)
      PRINT *, V
      CALL GMTIME(951782400, V)
      PRINT *, V
      CALL GMTIME(-1, V)
      PRINT *, V
C     both are of the same second, or the next try is
    5 I = TIME()
      CALL LTIME(I, V)
      CALL IDATE(D)
      CALL ITIME(T)
      CALL DATE_AND_TIME(DAY, TIM, ZONE, VALUES)
      CALL FDATE(F)
      C = FCTIME(TIME())
      IF (TIME() .NE. I) GO TO 5
      PRINT *, D(1) .EQ. V(4), D(2) .EQ. V(5) + 1,
     &         D(3) .EQ. V(6) + 1900
      PRINT *, T(1) .EQ. V(3), T(2) .EQ. V(2), T(3) .EQ. V(1)
      READ (DAY, '(I4, 2I2)') W(1), W(2), W(3)
      READ (TIM, '(3I2, 1X, I3)') W(5), W(6), W(7), W(8)
      READ (ZONE, '(I3, I2)') I, J
      W(4) = I * 60 + SIGN(J, I)
      DO 10 I = 1, 8
   10 IF (W(I) .NE. VALUES(I)) PRINT *, 'DIFFERENT', I
      PRINT *, VALUES(1) .EQ. D(3), VALUES(5) .EQ. T(1), F .EQ. C,
     &         FFDATE() .EQ. C
      CALL CTIME(951782400_8, C)
      PRINT *, C(20:24)
C     only some
      ZONE = '?????'
      CALL DATE_AND_TIME(ZONE=ZONE(1:3))
      PRINT *, ZONE(4:5)
      CALL DATE_AND_TIME(VALUES=WIDE, DATE=DAY)
      PRINT *, WIDE(1) .GE. VALUES(1)
      K = TIME8()
      X = SECNDS(0.0)
      PRINT *, X .GE. 0.0, X .LT. 86400.0, SECNDS(X) .LT. 60.0
C     too short for it
      C = 'x'
      CALL CTIME(0_8, C(1:10))
      PRINT *, '[', C(1:10), ']'
      END
C     the functions: a name is one or the other in a unit
      CHARACTER*30 FUNCTION FFDATE()
      FFDATE = FDATE()
      END
      CHARACTER*30 FUNCTION FCTIME(I)
      FCTIME = CTIME(I)
      END
