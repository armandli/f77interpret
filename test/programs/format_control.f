C     Positions, records, groups and reversion.
      PROGRAM FMTCTL
      WRITE (*, '(1X, I2, 3X, I2, TR2, I2)') 1, 2, 3
      WRITE (*, '(T5, I1, T1, I1, T10, I1)') 1, 2, 3
      WRITE (*, '(''abcdef'', TL4, I1, T6, I1)') 1, 2
      WRITE (*, '(''abcdef'', TL9, I1)') 1
      WRITE (*, '(''abcdef'', T2, I1, 2X, I1)') 1, 2
      WRITE (*, '(I3, 10X)') 1
      WRITE (*, '(''abcdef'', TL3)')
      WRITE (*, '(I3 / I3 // I3)') 1, 2, 3
      WRITE (*, '(3/, I3)') 4
      WRITE (*, 10) 1, 2
      WRITE (*, 10) 1, 2, 3
 10   FORMAT (' a', I2, ' b', I2, :, ' c', I2, ' d')
      WRITE (*, 20) (I, I = 1, 7)
 20   FORMAT ('head', I3, 2(' g', I2, 1X, I2))
      WRITE (*, '(2(I2, 2(I3)), I4)') (I, I = 1, 12)
      WRITE (*, '(I2, (I3, I3))') (I, I = 1, 6)
      WRITE (*, '(2(2(I1), 1X))') (I, I = 1, 9)
C     the scale factor and SP stay on after reversion
      WRITE (*, '(F8.2, 2P, SP, F8.2)') (1.5, I = 1, 4)
      WRITE (*, 30)
 30   FORMAT ('it''s', 1X, "a ""text""", 1X, 6HO'Hare)
      WRITE (*, 40)
 40   FORMAT ()
      PRINT 40
      PRINT '(A)'
      PRINT 50, 'x', 'y'
 50   FORMAT ('1', A)
      WRITE (*, '(A, $)') 'one line'
      WRITE (*, '(A)') ' of two'
      WRITE (*, '(I1, $)') 1, 2, 3
      PRINT *, 'list'
      WRITE (*, '(I5, $, /, I5)') 4, 5
C     '$' after a move to the left: the next one goes on from there
      WRITE (*, '(A, T3, A, $)') 'abcdefg', 'X'
      WRITE (*, '(A)') 'Y'
      WRITE (*, '(T2, A)') 'end'
      END
